@ Copyright (C) 2025 Langning Chen
@
@ This file is part of miniapp.
@
@ miniapp is free software: you can redistribute it and/or modify
@ it under the terms of the GNU General Public License as published by
@ the Free Software Foundation, either version 3 of the License, or
@ (at your option) any later version.
@
@ miniapp is distributed in the hope that it will be useful,
@ but WITHOUT ANY WARRANTY; without even the implied warranty of
@ MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
@ GNU General Public License for more details.
@
@ You should have received a copy of the GNU General Public License
@ along with miniapp.  If not, see <https://www.gnu.org/licenses/>.
@
@ 目标设备自带 libstdc++ 只导出到 GLIBCXX_3.4.22，而交叉工具链（GCC 9.5）在
@ -std=c++17 下会把 std::hash<std::string> 与按值传递 std::string 的内联代码
@ 展开成 GLIBCXX_3.4.26 才有的 basic_string::data() 调用，运行期会报
@ undefined symbol。这里按 Itanium C++ ABI 直接提供该符号的实现：
@ 非 const 的 data() 只返回内部数据指针，语义与新版 libstdc++ 完全一致。

    .syntax unified
    .text

@ std::__cxx11::basic_string<char>::data() & -> char*
    .globl  _ZNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEE4dataEv
    .type   _ZNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEE4dataEv, %function
    .align  2
_ZNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEE4dataEv:
    ldr     r0, [r0]
    bx      lr
    .size   _ZNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEE4dataEv, .-_ZNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEE4dataEv

    .section .note.GNU-stack,"",%progbits
