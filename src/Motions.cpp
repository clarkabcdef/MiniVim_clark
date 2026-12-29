#include "Motions.hpp"

#include <algorithm>
#include <cctype>

#include "TextLayout.hpp"

namespace sjtu {
namespace {

bool SamePosition(Position a, Position b) {
    return a.row_ == b.row_ && a.column_ == b.column_;
}

//把位置限制在Normal模式允许的范围内:行内最后一个字符,空行只能是第0列
Position ClampToLine(const Buffer& buffer, Position position) {
    if (buffer.GetLineCount() == 0) {
        return {0, 0};
    }
    if (position.row_ >= buffer.GetLineCount()) {
        position.row_ = buffer.GetLineCount() - 1;
    }
    const std::string& line = buffer.GetLineAt(position.row_);
    const std::size_t max_column = line.empty() ? 0 : line.size() - 1;
    if (position.column_ > max_column) {
        position.column_ = max_column;
    }
    return position;
}

//字符相邻向右的位置:行末进入下一行行首,文件末尾原地不动
Position StepCharForward(const Buffer& buffer, Position position) {
    const std::string& line = buffer.GetLineAt(position.row_);
    if (position.column_ + 1 < line.size()) {
        ++position.column_;
        return position;
    }
    if (position.row_ + 1 < buffer.GetLineCount()) {
        ++position.row_;
        position.column_ = 0;
    }
    return position;
}

//字符相邻向左的位置:行首回到上一行行末,文件开头原地不动
Position StepCharBackward(const Buffer& buffer, Position position) {
    if (position.column_ > 0) {
        --position.column_;
        return position;
    }
    if (position.row_ > 0) {
        --position.row_;
        const std::string& previous = buffer.GetLineAt(position.row_);
        position.column_ = previous.empty() ? 0 : previous.size() - 1;
    }
    return position;
}

//字符分类:big为true时只区分空白/非空白(Vim的WORD),否则区分空白/关键字/标点
int ClassIndex(char value, bool big) {
    if (IsBlankCharacter(value)) {
        return -1;
    }
    if (big) {
        return 0;
    }
    return IsWordCharacter(value) ? 0 : 1;
}

bool IsBlankOnlyLine(const std::string& line) {
    for (char value : line) {
        if (!IsBlankCharacter(value)) {
            return false;
        }
    }
    return true;
}

//w/e落到下一行:空行是停点,全是空格的行要跳过
bool NextLineWordPosition(const Buffer& buffer, std::size_t row, Position& result) {
    for (std::size_t next = row + 1; next < buffer.GetLineCount(); ++next) {
        const std::string& line = buffer.GetLineAt(next);
        if (line.empty()) {
            result = Position{next, 0};
            return true;
        }
        if (IsBlankOnlyLine(line)) {
            continue;
        }
        result = Position{next, FirstNonBlankColumn(line)};
        return true;
    }
    return false;
}

//向前跳过连续的空白,跨行时同样生效
Position SkipBlanksBackward(const Buffer& buffer, Position position) {
    while (true) {
        const std::string& line = buffer.GetLineAt(position.row_);
        if (line.empty()) {
            return position;
        }
        if (position.column_ >= line.size()) {
            position.column_ = line.size() - 1;
        }
        if (!IsBlankCharacter(line[position.column_])) {
            return position;
        }
        const Position previous = StepCharBackward(buffer, position);
        if (SamePosition(previous, position)) {
            return position;
        }
        position = previous;
    }
}

Position StepWordForward(const Buffer& buffer, Position position, bool big) {
    const std::string& line = buffer.GetLineAt(position.row_);
    if (line.empty()) {
        Position next_position;
        if (NextLineWordPosition(buffer, position.row_, next_position)) {
            return next_position;
        }
        return position;
    }
    if (position.column_ >= line.size()) {
        position.column_ = line.size() - 1;
    }

    if (IsBlankCharacter(line[position.column_])) {
        std::size_t column = position.column_;
        while (column < line.size() && IsBlankCharacter(line[column])) {
            ++column;
        }
        if (column < line.size()) {
            return {position.row_, column};
        }
        Position next_position;
        if (NextLineWordPosition(buffer, position.row_, next_position)) {
            return next_position;
        }
        //文件末尾:Vim的w会停在最后一个字符上
        if (!line.empty() && position.column_ != line.size() - 1) {
            return {position.row_, line.size() - 1};
        }
        return position;
    }

    const int cls = ClassIndex(line[position.column_], big);
    std::size_t column = position.column_;
    while (column < line.size() && !IsBlankCharacter(line[column]) &&
           ClassIndex(line[column], big) == cls) {
        ++column;
    }
    while (column < line.size() && IsBlankCharacter(line[column])) {
        ++column;
    }
    if (column < line.size()) {
        return {position.row_, column};
    }
    Position next_position;
    if (NextLineWordPosition(buffer, position.row_, next_position)) {
        return next_position;
    }
    //文件末尾:停在最后一个字符上,w才有“走到词尾”的效果
    if (position.column_ != line.size() - 1) {
        return {position.row_, line.size() - 1};
    }
    return position;
}

Position StepWordEnd(const Buffer& buffer, Position position, bool big) {
    Position current = StepCharForward(buffer, position);
    if (SamePosition(current, position)) {
        return position;
    }

    while (true) {
        const std::string& line = buffer.GetLineAt(current.row_);
        if (line.empty() || IsBlankOnlyLine(line)) {
            //e不把空行/全空格行当停点,继续向下一行找词尾
            const Position next = StepCharForward(buffer, current);
            if (SamePosition(next, current)) {
                return current;
            }
            current = next;
            continue;
        }
        if (current.column_ >= line.size()) {
            current.column_ = line.size() - 1;
        }
        if (!IsBlankCharacter(line[current.column_])) {
            break;
        }
        const Position next = StepCharForward(buffer, current);
        if (SamePosition(next, current)) {
            return current;
        }
        current = next;
    }

    const std::string& line = buffer.GetLineAt(current.row_);
    const int cls = ClassIndex(line[current.column_], big);
    while (current.column_ + 1 < line.size() &&
           !IsBlankCharacter(line[current.column_ + 1]) &&
           ClassIndex(line[current.column_ + 1], big) == cls) {
        ++current.column_;
    }
    return current;
}

Position StepWordBackward(const Buffer& buffer, Position position, bool big) {
    Position current = StepCharBackward(buffer, position);
    if (SamePosition(current, position)) {
        return position;
    }
    current = SkipBlanksBackward(buffer, current);

    const std::string& line = buffer.GetLineAt(current.row_);
    if (line.empty()) {
        return current;
    }
    if (current.column_ >= line.size()) {
        current.column_ = line.size() - 1;
    }
    if (IsBlankCharacter(line[current.column_])) {
        return current;
    }
    const int cls = ClassIndex(line[current.column_], big);
    while (current.column_ > 0 && !IsBlankCharacter(line[current.column_ - 1]) &&
           ClassIndex(line[current.column_ - 1], big) == cls) {
        --current.column_;
    }
    return current;
}

Position StepWordEndBackward(const Buffer& buffer, Position position, bool big) {
    Position current = StepCharBackward(buffer, position);
    if (SamePosition(current, position)) {
        return position;
    }

    //从行首往回退时,落点已经是上一行最后一个字符(前一个词的词尾),不能再往词首走
    const bool crossed_line = position.column_ == 0 && current.row_ + 1 == position.row_;
    const std::string& line = buffer.GetLineAt(current.row_);
    if (!crossed_line && !line.empty() && current.column_ < line.size() &&
        !IsBlankCharacter(line[current.column_])) {
        //光标本来就在词首时,退回来的字符属于另一个词,直接就是上一个词的词尾
        const std::string& original_line = buffer.GetLineAt(position.row_);
        const int original_class = position.column_ < original_line.size()
                                       ? ClassIndex(original_line[position.column_], big)
                                       : -1;
        const int current_class = ClassIndex(line[current.column_], big);
        if (original_class < 0 || current_class != original_class) {
            return current;
        }
        //还在同一个词里:先退到词首,再向前一个词的回退交给后面的跳空白
        const int cls = current_class;
        while (current.column_ > 0 && !IsBlankCharacter(line[current.column_ - 1]) &&
               ClassIndex(line[current.column_ - 1], big) == cls) {
            --current.column_;
        }
        const Position previous = StepCharBackward(buffer, current);
        if (SamePosition(previous, current)) {
            //没有更早的词:ge回到文件第一行第一个字符
            return {0, 0};
        }
        current = previous;
    }

    return SkipBlanksBackward(buffer, current);
}

bool IsBracketCharacter(char value) {
    return value == '(' || value == ')' || value == '[' || value == ']' || value == '{' ||
           value == '}';
}

char MatchingBracket(char value) {
    switch (value) {
    case '(':
        return ')';
    case ')':
        return '(';
    case '[':
        return ']';
    case ']':
        return '[';
    case '{':
        return '}';
    case '}':
        return '{';
    default:
        return value;
    }
}

//%的落点:光标处(或本行之后)的括号的另一半
Position MatchBracketTarget(const Buffer& buffer, Position position) {
    const std::string& line = buffer.GetLineAt(position.row_);
    if (line.empty()) {
        return position;
    }
    std::size_t index = position.column_ < line.size() ? position.column_ : line.size() - 1;
    while (index < line.size() && !IsBracketCharacter(line[index])) {
        ++index;
    }
    if (index >= line.size()) {
        return position;
    }

    const char bracket = line[index];
    const char other = MatchingBracket(bracket);
    const bool forward = bracket == '(' || bracket == '[' || bracket == '{';

    int depth = 0;
    Position current{position.row_, index};
    while (true) {
        const Position next = forward ? StepCharForward(buffer, current) : StepCharBackward(buffer, current);
        if (SamePosition(next, current)) {
            return position;
        }
        current = next;
        const std::string& current_line = buffer.GetLineAt(current.row_);
        if (current.column_ >= current_line.size()) {
            continue;
        }
        const char value = current_line[current.column_];
        if (value == bracket) {
            ++depth;
        } else if (value == other) {
            if (depth == 0) {
                return current;
            }
            --depth;
        }
    }
}

//按count重复一次“单步移动”,走不动就提前停下
template <typename Step>
Position RepeatStep(Position position, std::size_t count, Step step) {
    for (std::size_t i = 0; i < count; ++i) {
        const Position next = step(position);
        if (SamePosition(next, position)) {
            break;
        }
        position = next;
    }
    return position;
}

} // namespace

bool IsBlankCharacter(char value) { return value == ' ' || value == '\t'; }

bool IsWordCharacter(char value) {
    const unsigned char byte = static_cast<unsigned char>(value);
    return std::isalnum(byte) != 0 || value == '_';
}

std::size_t FirstNonBlankColumn(const std::string& line) {
    for (std::size_t index = 0; index < line.size(); ++index) {
        if (!IsBlankCharacter(line[index])) {
            return index;
        }
    }
    //整行都是空白时,Vim把光标放在最后一个字符上;空行只能是第0列
    return line.empty() ? 0 : line.size() - 1;
}

MotionType TypeOfMotion(Motion motion) {
    switch (motion) {
    case Motion::LineEnd:
    case Motion::WordEnd:
    case Motion::BigWordEnd:
    case Motion::WordEndBackward:
    case Motion::BigWordEndBackward:
    case Motion::MatchBracket:
        return MotionType::CharwiseInclusive;
    case Motion::Up:
    case Motion::Down:
    case Motion::FileStart:
    case Motion::FileEnd:
        return MotionType::Linewise;
    default:
        return MotionType::CharwiseExclusive;
    }
}

Position ComputeMotionTarget(const Buffer& buffer, Position from, Motion motion,
                             std::optional<std::size_t> count, std::size_t desired_column) {
    if (buffer.GetLineCount() == 0) {
        return {0, 0};
    }
    std::size_t repeat = count.value_or(1);
    if (repeat == 0) {
        repeat = 1;
    }
    Position position = ClampToLine(buffer, from);
    const std::size_t last_row = buffer.GetLineCount() - 1;

    switch (motion) {
    case Motion::Left:
        position.column_ = position.column_ >= repeat ? position.column_ - repeat : 0;
        return position;
    case Motion::Right: {
        const std::string& line = buffer.GetLineAt(position.row_);
        const std::size_t max_column = line.empty() ? 0 : line.size() - 1;
        position.column_ = std::min(position.column_ + repeat, max_column);
        return position;
    }
    case Motion::Up: {
        position.row_ = position.row_ >= repeat ? position.row_ - repeat : 0;
        const std::string& line = buffer.GetLineAt(position.row_);
        position.column_ = RenderColumnToBufferColumn(line, desired_column);
        return ClampToLine(buffer, position);
    }
    case Motion::Down: {
        position.row_ = std::min(position.row_ + repeat, last_row);
        const std::string& line = buffer.GetLineAt(position.row_);
        position.column_ = RenderColumnToBufferColumn(line, desired_column);
        return ClampToLine(buffer, position);
    }
    case Motion::LineStart:
        position.column_ = 0;
        return position;
    case Motion::FirstNonBlank:
        position.column_ = FirstNonBlankColumn(buffer.GetLineAt(position.row_));
        return position;
    case Motion::LineEnd: {
        position.row_ = std::min(position.row_ + (repeat - 1), last_row);
        const std::string& line = buffer.GetLineAt(position.row_);
        position.column_ = line.empty() ? 0 : line.size() - 1;
        return position;
    }
    case Motion::FileStart: {
        position.row_ = count.has_value() ? std::min(repeat - 1, last_row) : 0;
        position.column_ = FirstNonBlankColumn(buffer.GetLineAt(position.row_));
        return position;
    }
    case Motion::FileEnd: {
        position.row_ = count.has_value() ? std::min(repeat - 1, last_row) : last_row;
        position.column_ = FirstNonBlankColumn(buffer.GetLineAt(position.row_));
        return position;
    }
    case Motion::NextLineFirstNonBlank: {
        if (position.row_ + 1 >= buffer.GetLineCount()) {
            return position; //已在最后一行:<CR>不移动
        }
        ++position.row_;
        position.column_ = FirstNonBlankColumn(buffer.GetLineAt(position.row_));
        return position;
    }
    case Motion::WordForward:
        return RepeatStep(position, repeat,
                          [&buffer](Position p) { return StepWordForward(buffer, p, false); });
    case Motion::WordEnd:
        return RepeatStep(position, repeat,
                          [&buffer](Position p) { return StepWordEnd(buffer, p, false); });
    case Motion::WordBackward: {
        Position result = RepeatStep(position, repeat,
                                     [&buffer](Position p) { return StepWordBackward(buffer, p, false); });
        if (SamePosition(result, position)) {
            return {0, 0}; //没有上一个词:到文件第一行第一个字符
        }
        return result;
    }
    case Motion::WordEndBackward: {
        Position result = RepeatStep(position, repeat,
                                     [&buffer](Position p) { return StepWordEndBackward(buffer, p, false); });
        if (SamePosition(result, position)) {
            return {0, 0};
        }
        return result;
    }
    case Motion::BigWordForward:
        return RepeatStep(position, repeat,
                          [&buffer](Position p) { return StepWordForward(buffer, p, true); });
    case Motion::BigWordEnd:
        return RepeatStep(position, repeat,
                          [&buffer](Position p) { return StepWordEnd(buffer, p, true); });
    case Motion::BigWordBackward: {
        Position result = RepeatStep(position, repeat,
                                     [&buffer](Position p) { return StepWordBackward(buffer, p, true); });
        if (SamePosition(result, position)) {
            return {0, 0};
        }
        return result;
    }
    case Motion::BigWordEndBackward: {
        Position result = RepeatStep(position, repeat,
                                     [&buffer](Position p) { return StepWordEndBackward(buffer, p, true); });
        if (SamePosition(result, position)) {
            return {0, 0};
        }
        return result;
    }
    case Motion::MatchBracket: {
        if (count.has_value()) {
            //{count}% 跳到文件的百分之count处,Vim的换算是(percent*行数+99)/100
            const std::size_t percent = *count;
            std::size_t row = (percent * buffer.GetLineCount() + 99) / 100;
            if (row > 0) {
                --row;
            }
            position.row_ = std::min(row, last_row);
            position.column_ = FirstNonBlankColumn(buffer.GetLineAt(position.row_));
            return position;
        }
        return MatchBracketTarget(buffer, position);
    }
    }
    return position;
}

} // namespace sjtu
