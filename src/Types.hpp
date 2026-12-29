/*
Types.hpp
这里放各模块共用的简单类型
注意字符下标和显示列不是一回事,一个Tab在Buffer中只有一个字符,在屏幕上可能占多列.
*/
#ifndef MINIVIM_TYPES_HPP
#define MINIVIM_TYPES_HPP

#include <cstddef>

namespace sjtu {

struct Position {
    //Buffer中的行号和字符下标;插入模式的column_可以等于该行长度
    size_t row_{0};
    size_t column_{0};
};

struct ScreenSize {
    //终端的*总*行数和*总*列数,包括底部用于显示命令或提示的那一行
    size_t rows_{0};
    size_t columns_{0};
};

struct Viewport {
    //top_是顶部可见的Buffer行号,left_是左侧可见的显示列
    //rows_和columns_是正文区域的高度和宽度,不包含底部提示行
    size_t top_{0};
    size_t left_{0};
    size_t rows_{1};
    size_t columns_{1};
};

//分别表示普通模式、插入模式、冒号命令行模式和可视模式
enum class Mode {
    Normal,
    Insert,
    CommandLine,
    Visual,
};

//Basic中只用到前四个;后面的是Advanced必需的光标移动,由按键生成
enum class Motion {
    Left,
    Down,
    Up,
    Right,
    LineStart,          // 0
    LineEnd,            // $
    FirstNonBlank,      // ^
    FileStart,          // gg
    FileEnd,            // G
    WordForward,        // w
    WordEnd,            // e
    WordBackward,       // b
    WordEndBackward,    // ge
    BigWordForward,     // W
    BigWordEnd,         // E
    BigWordBackward,    // B
    BigWordEndBackward, // gE
    MatchBracket,       // %
    NextLineFirstNonBlank, // Normal模式的<CR>
};

//一个motion被操作符消费时,决定它覆盖字符区间的方式
enum class MotionType {
    CharwiseExclusive, // 到目标字符之前为止,如 w,h,l
    CharwiseInclusive, // 包含目标字符,如 e,$,%
    Linewise,          // 整行,如 j,k,gg,G
};

//一段文本区间:字符区间是左闭右开的,整行区间用[begin.row_, end.row_)表示
struct TextRange {
    Position begin_{};
    Position end_{};
    bool linewise_{false};
};

} // namespace sjtu

#endif // MINIVIM_TYPES_HPP
