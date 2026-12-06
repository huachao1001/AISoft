# 把 7-Zip 汇编里的共享 include 改写成绝对路径。
#
# ── 为什么需要这一步 ──
#
# 7-Zip 的 `Asm/x86/*.asm` 都以 `include ../../../../Asm/x86/7zAsm.asm`（或
# 简写 `include 7zAsm.asm`）引用共享宏。MASM 按**当前工作目录**解析相对
# include，而 CMake 的 `ASM_MASM` 规则固定以构建目录为 CWD——于是那些相对
# 路径指到不存在的地方，汇编失败。
#
# 这个脚本生成一份内容相同、但把那条 include 换成绝对路径的副本。用脚本
# 而不是 `file(READ)/file(WRITE)`：后者在**配置期**就把文件写好了，CMake
# 不会为它建立生成依赖，增量构建时会拿旧内容。
#
# 参数：-DIN=<源 .asm> -DSHARED=<7zAsm.asm 绝对路径> -DOUT=<输出 .asm>
set(_text "")
file(READ "${IN}" _text)
string(REPLACE "include ../../../../Asm/x86/7zAsm.asm"
               "include ${SHARED}" _text "${_text}")
string(REPLACE "include 7zAsm.asm"
               "include ${SHARED}" _text "${_text}")
file(WRITE "${OUT}" "${_text}")
