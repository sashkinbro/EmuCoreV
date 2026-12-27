// archive.cpp calls std::ftell/std::fseek, which util/fs.h turns into the MinGW-only
// _ftelli64/_fseeki64 macros on Windows hosts. Declare them in std so the file builds unchanged.
#include <cstdio>
#include <util/fs.h>
namespace std {
using ::_fseeki64;
using ::_ftelli64;
}
#include "../../main/cpp/emucorev/src/savestate/archive.cpp"

// SceGxm.cpp asks which thread of the game it runs on. The linker leaves other missing things out, but not a thread_local one; none runs here.
struct ThreadState;
extern thread_local ThreadState *g_tls_guest_thread;
thread_local ThreadState *g_tls_guest_thread = nullptr;
