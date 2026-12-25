#!/usr/bin/env python3
"""Run the real startup Load block, shared pause scope and controller pause methods.

Only the environment/audio/kernel side effects and actual Load implementation are
host probes: no firmware/device/Vulkan is required. Extraction asserts unique
production markers so source refactors fail visibly instead of testing stale code.
Run from any directory: python app/src/test/host/run_startup_pause_tests.py
"""
from pathlib import Path
import subprocess,os,shutil,sys
if os.name == "nt" and Path("C:/msys64/ucrt64/bin").is_dir():
 os.environ["PATH"]="C:/msys64/ucrt64/bin;"+os.environ["PATH"]
root=Path(__file__).resolve().parents[4];out=root/'app/build/startup-pause-probe';out.mkdir(parents=True,exist_ok=True)
def block(s,marker):
 assert s.count(marker)==1, f'Expected exactly one production marker: {marker}'
 p=s.index(marker);a=s.index('{',p);depth=0
 for i in range(a,len(s)):
  depth+=(s[i]=='{')-(s[i]=='}')
  if depth==0:return s[p:i+1]
 raise AssertionError(f'Unterminated production block: {marker}')
controller=(root/'app/src/main/cpp/emucorev/ECV/ECV/app/src/session_controller.cpp').read_text()
android=(root/'app/src/main/cpp/emucorev/ECV/ECV/session/launch.cpp').read_text()
if '--baseline' in sys.argv:
 android=subprocess.check_output(['git','show','HEAD:app/src/main/cpp/emucorev/ECV/ECV/session/launch.cpp'],cwd=root,text=True)
bridge=(root/'app/src/main/cpp/emucorev/src/savestate_bridge.cpp').read_text()
startup=block(android,'        if (!load_state_path.empty()) {')
completion_marker='        if (startup_state_operation.owns_lock())'
assert android.count(completion_marker)==1
completion_start=android.index(completion_marker)
completion=android[completion_start:android.index('\n\n        if (auto request',completion_start)]
guard=block((root/'app/src/main/cpp/emucorev/include/emucorev/savestate/session_pause.h').read_text(),'class ScopedSaveStatePause')+';'
cpp=r'''
#include <atomic>
#include <mutex>
#include <string>
#include <utility>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>
#include <kernel/process_clock_pause.h>
uint64_t fake_now=1000;uint64_t rtc_get_ticks(uint64_t){return fake_now++;}
namespace guest_clock {void freeze(){} void thaw(){}}
bool is_native_library(int){return false;}
#define LOG_INFO(...) ((void)0)
#define LOG_ERROR(...) ((void)0)
#define LOG_WARN(...) ((void)0)
namespace fmt {template<class...T> std::string format(const char*f,T&&...){return f;}}
struct Kernel {bool paused=false;ProcessClockPause process_clock_pause; bool is_threads_paused(){return paused;}void pause_threads(){paused=true;}void resume_threads(){paused=false;}};
struct Audio {bool adapter=true,paused=false,new_port_started=false;int calls=0;std::atomic<float> global_volume=1.f;void set_global_volume(float v){global_volume=v;}void switch_state(bool p){++calls;paused=p;if(!p)new_port_started=true;}};
struct Env {Kernel kernel;Audio audio;bool drop_inputs=false;struct {std::atomic<bool> host_input_intercepted=false;}ctrl;struct {std::atomic<bool> active=false;}load_warmup;struct {void set_shell_suspended(bool){}}display;struct R {std::atomic<bool> paused=false;float res_multiplier=1;void set_shell_suspended(bool){}} renderer_value;R *renderer=&renderer_value;};
namespace app {
enum class AppSessionPhase {Idle,Launching,Running,Stopping};
enum class AppSessionPauseReason:uint32_t {None=0,Menu=2,Background=4,SaveState=8,LoadWarmup=16};
enum class AppSessionStopReason {LaunchFailure};
uint32_t to_pause_mask(AppSessionPauseReason p){return uint32_t(p);}
struct AppSessionController {Env &emuenv;std::mutex mutex;std::atomic<AppSessionPhase> current_phase=AppSessionPhase::Running;std::atomic<uint32_t> active_pause_reasons=0;bool input_intercepted=false,save_state_draining=false,warm_applied=false;float warm_saved_volume=1.f;int active_launch_request=0;bool set_pause_reason(AppSessionPauseReason,bool);void apply_runtime_state_locked();};
'''
cpp+=block(controller,'bool AppSessionController::set_pause_reason')+'\n'+block(controller,'void AppSessionController::apply_runtime_state_locked')+'\n}\n'
cpp+='app::AppSessionController *global_controller=nullptr;auto *get_app_session_controller(){return global_controller;}\nnamespace emucorev::savestate { '+guard+' }\nusing emucorev::savestate::ScopedSaveStatePause;\n'
cpp+=r'''
bool restore_paused=false,restore_ok=true;int cleanup_count=0,cleanup_audio_calls=0,restore_calls=0;
bool progress_active=false,finish_seen=false,completed_after_resume=false;std::vector<float> progress_values;
void report_launch_state_progress_impl(float progress,bool active){progress_active=active;if(active)progress_values.push_back(progress);else{finish_seen=true;completed_after_resume=!global_controller->emuenv.kernel.paused&&global_controller->emuenv.audio.new_port_started;}}
struct Result {std::string error="deliberate restore failure";bool ok()const{return restore_ok;}};
namespace emucorev::savestate { Result load_state(Env &env,const std::string &,bool,const std::function<void(float,const char*)> &progress={}){++restore_calls;restore_paused=env.kernel.paused&&env.audio.paused;env.audio.new_port_started=false;if(progress){progress(.02f,"prepare");progress(.8f,"memory");progress(1.f,"done");}return {};} }
namespace emucorev::live_resolution {enum class Result{Applied,Unchanged,Failed};float max_supported_multiplier(Env &){return 4;}Result apply(Env &,float,std::string &){return Result::Applied;}}
struct Host{void on_launch_state_progress(float p,bool a){report_launch_state_progress_impl(p,a);}void on_save_state_load_error(const std::string &){progress_active=false;}} host;
// JNI frame delivery belongs to the first-present test; this probe verifies
// startup keeps its loading state pending when the IO phase alone completes.
void register_state_frame_readiness(Env::R &) {}
void startup(Env *emuenv,app::AppSessionController *session_controller) {
std::string load_state_path="fixture";int exit_code=0;const float configured_resolution=0;
std::mutex operation_mutex;std::unique_lock startup_state_operation(operation_mutex);progress_active=true;
auto cleanup_launch=[&](app::AppSessionStopReason){++cleanup_count;cleanup_audio_calls=emuenv->audio.calls;session_controller->current_phase=app::AppSessionPhase::Idle;emuenv->audio.adapter=false;};
do {
'''+startup+'\n'+completion+r'''
}while(false);
}
int main(){int failed=0;auto check=[&](bool ok,const char *name){std::printf("%s %s\n",ok?"PASS":"FAIL",name);failed+=!ok;};
Env env;app::AppSessionController c{env};global_controller=&c;
startup(&env,&c);check(restore_paused,"startup restore is inside kernel/audio pause");check(env.audio.new_port_started,"startup restored stopped audio port resumes");
check(progress_values.size()==3&&progress_values.front()==.02f*.35f&&progress_values.back()==.35f,"startup forwards actual core progress as the restore share of one bar");check(!finish_seen&&progress_active,"startup leaves overlay pending until actual restored presentation");
restore_paused=false;{ScopedSaveStatePause pause(get_app_session_controller());check(bool(pause),"JNI pause acquired");emucorev::savestate::load_state(env,"fixture",true);}check(restore_paused&&env.audio.new_port_started,"JNI restore paused and resumed");
c.set_pause_reason(app::AppSessionPauseReason::Menu,true);c.set_pause_reason(app::AppSessionPauseReason::Background,true);startup(&env,&c);check(env.kernel.paused&&env.audio.paused&&!env.audio.new_port_started&&c.active_pause_reasons==6,"startup preserves Menu and Background reasons");
c.set_pause_reason(app::AppSessionPauseReason::Menu,false);c.set_pause_reason(app::AppSessionPauseReason::Background,false);restore_ok=false;startup(&env,&c);const int calls=cleanup_audio_calls;check(cleanup_count==1&&c.current_phase==app::AppSessionPhase::Idle,"failed restore cleans stopped session");check(env.audio.calls==calls,"no resume after cleanup");
const int old_restore_calls=restore_calls;startup(&env,&c);check(restore_calls==old_restore_calls,"inactive startup cannot invoke restore");
check(!progress_active,"failed or inactive startup clears loading overlay");
{ScopedSaveStatePause pause(nullptr);check(!pause,"null controller cannot acquire pause");}
return failed?1:0;}
'''
(out/'probe.cpp').write_text(cpp)
gpp=os.environ.get('CXX') or shutil.which('g++');assert gpp, 'A host C++20 compiler (CXX or g++) is required';subprocess.run([gpp,'-std=c++20','-O0','-pthread','-I'+str(root/'app/src/main/cpp/emucorev/ECV/ECV/kernel/include'),str(out/'probe.cpp'),'-o',str(out/'probe.exe')],check=True)
r=subprocess.run([str(out/'probe.exe')],capture_output=True,text=True);print(r.stdout);(out/'result.log').write_text(r.stdout+r.stderr);print(r.stderr,end='');raise SystemExit(r.returncode)
