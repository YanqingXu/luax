#pragma once

/**
 * @file utf8_library.hpp
 * @brief 严格的 Unicode 标量 UTF-8 操作，不依赖区域设置或 Unicode 规范化。
 *
 * 所有位置均为从 1 开始的字节位置；负数位置从末尾计数。
 * 索引和码点必须是整数值，不接受字符串或数值强制转换。
 * validate(s) 返回 true 或 false,bad_byte。len(s,i=1,j=-1) 返回标量
 * 数量或 nil,bad_byte。位置或类型无效时抛出异常。错误字节指向无效
 * 序列的开头，不一定是第一个格式错误的续字节。
 * len/codepoint 选取起始位置落在闭字节区间 [i,j] 内的标量；标量
 * 可以在 j 之后结束。i 须在 [1,#s+1]，j 须在 [0,#s]；空区间没有值。
 * codepoint(s,i=1,j=i) 返回选中的每个标量，遇到无效 UTF-8 时抛出异常。
 * char(...) 构造标量；codes(s) 返回 iterator,s,0，并在推进时验证。
 * offset(s,n,i=(n<0 and #s+1 or 1)) 先验证整个字符串，
 * 再返回从 i 开始的第 n 个标量起点；n=0 则查找包含字节 i 的标量。
 * n 非零时要求 i 位于边界；#s+1 是有效的哨兵边界。
 * 字符串范围外的偏移返回 nil。所有操作均不接受代理项标量。
 */

namespace luax::core {
class LuaState;
class Table;
void installUtf8Library(LuaState& state, Table& environment);
} // 命名空间 luax::core
