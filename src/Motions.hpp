/*
Motions.hpp
把所有光标移动的计算从Window里独立出来:Window只负责“把光标放到哪里”,
这里负责“这个motion应该落在哪里、它覆盖的范围是字符还是整行”.
Advanced的 w/e/b/ge/W/E/B/gE/% 都在这里实现,操作符(d/c/y)也复用同一套计算.
*/
#ifndef MINIVIM_MOTIONS_HPP
#define MINIVIM_MOTIONS_HPP

#include <cstddef>
#include <optional>
#include <string>

#include "Buffer.hpp"
#include "Types.hpp"

namespace sjtu {

bool IsBlankCharacter(char value);
bool IsWordCharacter(char value);
std::size_t FirstNonBlankColumn(const std::string& line);
MotionType TypeOfMotion(Motion motion);

//计算一次移动的落点.count为nullopt表示用户没输入计数(gg/G/%需要区分这一点);
//desired_column是j/k使用的目标显示列(curswant).
Position ComputeMotionTarget(const Buffer& buffer, Position from, Motion motion,
                             std::optional<std::size_t> count, std::size_t desired_column);

} // namespace sjtu

#endif // MINIVIM_MOTIONS_HPP