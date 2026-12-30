#!/usr/bin/env python3
# EmuCoreV project / Copyright (C) 2026 EmuCoreV team
"""Registers read at the place an index register gives, with the production code on a Builder that works with numbers.

An index register counts pairs of registers in the commands that number pairs, and single registers in the ones that number
single registers. Cel Damage HD takes one element of a matrix with such a command (OR): with pairs everywhere it was an
element of another matrix, and the black outlines went up over half of the picture.

And numbers a command carries itself: a command that writes one channel takes what stands for that channel.
"""
from pathlib import Path
import os, shutil, subprocess

root = Path(__file__).resolve().parents[4]
shader = root / 'app/src/main/cpp/emucorev/ECV/ECV/shader/src'
out = root / 'app/build/shader-register-index-probe'
out.mkdir(parents=True, exist_ok=True)

def block(source, marker):
    start = source.index(marker)
    depth = 0
    for end in range(source.index('{', start), len(source)):
        depth += (source[end] == '{') - (source[end] == '}')
        if source[end] == '}' and not depth:
            return source[start:end + 1]
    raise AssertionError(marker)

utilities = (shader / 'usse_utilities.cpp').read_text(encoding='utf-8')
helpers = (shader / 'usse_decode_helpers.cpp').read_text(encoding='utf-8')
finalize = block(utilities, 'spv::Id finalize(')
load = utilities[utilities.index('    spv::Id idx_in_arr_1 = spv::NoResult;'):]
immediate = block(utilities[utilities.index('spv::Id load('):], '            if (dest_comp_count == 1) {')
place = load[load.index('    bool odd_offset = false;'):load.index('    const int num_comp_in_single_float')]
decoders = [block(helpers, 'static void double_reg('), block(helpers, 'static RegisterBank decode_src12_bank('), block(helpers, 'Operand &decode_src12(')]

cpp = r'''
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>
#define LOG_ERROR(...) ((void)0)
using Imm1=uint8_t;using Imm2=uint8_t;using Imm4=uint8_t;using Imm5=uint8_t;using Imm6=uint8_t;
enum class SwizzleChannel{C_X,C_Y,C_Z,C_W,C_0,C_1};
using Swizzle4=std::array<SwizzleChannel,4>;
#define SWIZZLE_CHANNEL_4_DEFAULT Swizzle4{SwizzleChannel::C_X,SwizzleChannel::C_Y,SwizzleChannel::C_Z,SwizzleChannel::C_W}
enum class RegisterBank{TEMP,OUTPUT,PRIMATTR,SECATTR,INDEXED1,INDEXED2,SPECIAL,IMMEDIATE,INVALID};
namespace usse{using OperandNum=uint16_t;struct Operand{OperandNum num=0;RegisterBank bank=RegisterBank::INVALID;Swizzle4 swizzle{};uint8_t index_step=2;};}
using usse::Operand;
void finalize_register(Operand&,bool,uint8_t,bool){}
bool is_default(const Swizzle4&s,int){return s==SWIZZLE_CHANNEL_4_DEFAULT;}
namespace spv{
using Id=int;constexpr Id NoResult=0;
enum{OpVectorExtractDynamic,OpBitwiseAnd,OpINotEqual,OpSelect,OpIAdd,OpIMul,OpShiftRightArithmetic,OpSGreaterThanEqual,OpAccessChain,StorageClassPrivate,NoPrecision};
struct Builder{
 std::vector<std::vector<int>>v{{}};std::vector<bool>known{false};int index_value=0;
 Id make(std::vector<int>x,bool k=false){v.push_back(x);known.push_back(k);return int(v.size())-1;}
 int one(Id i){return v.at(i).at(0);}
 Id getTypeId(Id){return 0;}Id makeIntType(int){return 0;}Id makeBoolType(){return 0;}Id makeVectorType(Id,int){return 0;}Id makePointer(int,Id){return 0;}
 int getNumComponents(Id i){return int(v.at(i).size());}bool isScalar(Id i){return v.at(i).size()==1;}bool isConstant(Id i){return known.at(i);}int getConstantScalar(Id i){return one(i);}
 Id makeIntConstant(int n){return make({n},true);}
 Id createLoad(Id,int){return make({index_value});}
 Id createBinOp(int op,Id,Id a,Id b){int x=one(a),y=one(b);switch(op){case OpBitwiseAnd:return make({x&y});case OpINotEqual:return make({x!=y});case OpIAdd:return make({x+y});case OpIMul:return make({x*y});case OpShiftRightArithmetic:return make({x>>y});default:return make({x>=y});}}
 Id createOp(int op,Id,const std::vector<Id>&a){if(op==OpAccessChain)return make({0});if(op==OpSelect)return make(one(a[0])?v[a[1]]:v[a[2]]);return make({v.at(a[0]).at(one(a[1]))});}
 Id createCompositeConstruct(Id,const std::vector<Id>&a){std::vector<int>r;for(Id i:a)r.push_back(one(i));return make(r);}
};}
namespace utils{spv::Id unwrap_type(spv::Builder&,spv::Id){return 0;}}
spv::Id get_correspond_constant_with_channel(spv::Builder&b,SwizzleChannel c){return b.make({c==SwizzleChannel::C_1?1:0},true);}
spv::Id apply_modifiers(spv::Builder&b,int,int flags,spv::Id v){return flags?b.make({-b.one(v)}):v;}
''' + '\n'.join(decoders) + '\n' + finalize + r'''
// every register holds its own number
std::vector<int> read(Operand op,int index,int shift_offset,Imm4 mask){
 spv::Builder b;b.index_value=index;struct{spv::Id indexes=0;}params;
 spv::Id idx_in_arr_1=0,idx_in_arr_2=0,finalize_offset=0;
''' + place + r'''
 const auto row=[&](spv::Id at){const int r=b.one(at)*4;return b.make({r,r+1,r+2,r+3});};
 return b.v[finalize(b,row(idx_in_arr_1),row(idx_in_arr_2),op.swizzle,finalize_offset,mask,odd_offset,any_offset)];
}
int one_channel(const Swizzle4&swizzle,Imm4 dest_mask,int flags){spv::Builder b;int utils=0;const int dest_comp_count=1;struct{Swizzle4 swizzle;int flags;}op{swizzle,flags};
''' + immediate.replace('return apply_modifiers(','return b.one(apply_modifiers(').replace('channel));','channel)));') + r'''
 return -99;}
int main(){int checks=0,failures=0;
 const auto check=[&](bool ok,const char*what,int a,int b,int c){checks++;if(!ok&&failures++<10)printf("FAIL %s: number %d, index %d, channel %d\n",what,a,b,c);};
 for(int number=0;number<16;number++)for(int index=0;index<24;index++){
  for(const bool pairs:{false,true}){
   Operand op;decode_src12(op,Imm6(number+(pairs?48:96)),0,1,pairs,7,false); // the registers sa[index + number]
   for(int from=0;from<4;from++)for(int shift=0;shift<3;shift++){
    op.swizzle[0]=SwizzleChannel(from);
    const auto got=read(op,index,shift,1);const int want=(pairs?2*(index+number):index+number)+shift+from;
    check(got.size()==1&&got[0]==want,pairs?"pairs":"single registers",number,index,from);
   }
   op.swizzle=SWIZZLE_CHANNEL_4_DEFAULT;const auto all=read(op,index,0,15);const int first=pairs?2*(index+number):index+number;
   check(all==std::vector<int>{first,first+1,first+2,first+3},pairs?"four of pairs":"four of single registers",number,index,0);
  }
 }
 // Cel Damage HD: the third element of the first row of the second matrix (sa32), index 19 and number 15
 Operand op;decode_src12(op,Imm6(96+15),0,1,false,7,false);op.swizzle[0]=SwizzleChannel::C_X;check(read(op,19,0,1)[0]==34,"Cel Damage",15,19,0);
 const auto zero=SwizzleChannel::C_0,unity=SwizzleChannel::C_1,x=SwizzleChannel::C_X;
 for(int at=0;at<4;at++)for(int flags:{0,1})for(const auto rest:{x,zero}){Swizzle4 s{rest,rest,rest,rest};s[at]=unity;check(one_channel(s,Imm4(1<<at),flags)==(flags?-1:1),"the 1 of one channel",at,flags,at);
  s={unity,unity,unity,unity};s[at]=zero;check(one_channel(s,Imm4(1<<at),flags)==0,"the 0 of one channel",at,flags,at);
  s={unity,unity,unity,unity};s[at]=x;check(one_channel(s,Imm4(1<<at),flags)==-99,"the number itself",at,flags,at);}
 printf("%d checks, %d failures\n",checks,failures);return failures?1:0;}
'''
(out / 'probe.cpp').write_text(cpp, encoding='utf-8')
if os.name == 'nt' and Path('C:/msys64/ucrt64/bin').is_dir():
    os.environ['PATH'] = 'C:/msys64/ucrt64/bin;' + os.environ['PATH']
compiler = os.environ.get('CXX') or shutil.which('g++')
assert compiler, 'A host C++20 compiler is required'
subprocess.run([compiler, '-std=c++20', '-O1', str(out / 'probe.cpp'), '-o', str(out / 'probe.exe')], check=True)
result = subprocess.run([str(out / 'probe.exe')], capture_output=True, text=True, timeout=20)
print(result.stdout + result.stderr)
raise SystemExit(result.returncode)
