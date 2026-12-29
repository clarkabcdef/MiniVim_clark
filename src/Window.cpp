#include "Window.hpp"

#include "Motions.hpp"
#include "TextLayout.hpp"

#include <algorithm>
#include <cctype>

namespace sjtu {


void Window::Resize(ScreenSize terminal_size) {
    //底部留一行给命令或提示,其余作为正文区域;正文行数和列数都至少取1
    //修改视口即可
    viewport_.rows_ = (terminal_size.rows_ > 1) ? terminal_size.rows_ - 1 : 1;//留一行
    viewport_.columns_ = (terminal_size.columns_ > 0) ? terminal_size.columns_ : 1;
}

void Window::ApplyMotion(const Buffer& buffer, Motion motion, std::optional<std::size_t> count) {
    //竖直移动单独处理:它们必须保留desired_column_,经过短行后再回来还能恢复目标列
    if (motion == Motion::Up) {
        MoveUp(buffer, count.value_or(1));
        ClampCursor(buffer);
        EnsureCursorVisible(buffer);
        return;
    }
    if (motion == Motion::Down) {
        MoveDown(buffer, count.value_or(1));
        ClampCursor(buffer);
        EnsureCursorVisible(buffer);
        return;
    }

    //{count}% 的count必须在1~100之间,否则整条命令失败
    if (motion == Motion::MatchBracket && count.has_value() &&
        (*count < 1 || *count > 100)) {
        return;
    }

    //已经在最后一行时,count>1的$失败,但curswant仍设为极大值
    if (motion == Motion::LineEnd && count.has_value() && *count > 1 &&
        cursor_.row_ + 1 == buffer.GetLineCount()) {
        desired_column_ = static_cast<std::size_t>(-1);
        return;
    }

    //其余移动的落点交给Motions统一计算,SetCursor负责钳制列并更新curswant
    const Position target = ComputeMotionTarget(buffer, cursor_, motion, count, desired_column_);
    SetCursor(buffer, target, false);

    //$ 的curswant是“无穷远”:之后按j/k经过任意长短的行都停在行尾
    if (motion == Motion::LineEnd) {
        desired_column_ = static_cast<std::size_t>(-1);
    }
}

void Window::EnsureCursorVisible(const Buffer& buffer) {
    //1. 光标高于或低于可见区域时,调整top_,使光标刚好进入区域
    //2. Vim的wrap行为会把超宽行折成多条屏幕行,所以竖直方向按“显示行”计算,
    //   并且不再做横向滚动(left_恒为0)
    const std::size_t width = std::max<std::size_t>(viewport_.columns_, 1);

    if (cursor_.row_ < viewport_.top_) {
        viewport_.top_ = cursor_.row_;
    }

    //光标在光标行内部所处的折行偏移
    std::size_t render_column = 0;
    if (cursor_.row_ < buffer.GetLineCount()) {
        const std::string& line = buffer.GetLineAt(cursor_.row_);
        render_column = BufferColumnToRenderColumn(line, cursor_.column_);
    }

    std::size_t offset = render_column / width;
    for (std::size_t row = viewport_.top_; row < cursor_.row_ && row < buffer.GetLineCount(); ++row) {
        offset += ScreenRowsForLine(buffer.GetLineAt(row), width);
    }

    //光标超出可见区域底部时,逐行下移top_,直到光标进入区域
    while (offset >= viewport_.rows_ && viewport_.top_ < cursor_.row_) {
        offset -= ScreenRowsForLine(buffer.GetLineAt(viewport_.top_), width);
        ++viewport_.top_;
    }

    viewport_.left_ = 0;
}

const Position& Window::GetCursor() const {
    //返回当前光标位置的只读引用
    return cursor_;
}

const Viewport& Window::GetViewport() const {
    //返回当前可见区域的只读引用,供Renderer绘制
   return viewport_;
}


void Window::SetCursor(const Buffer& buffer, Position position, bool allow_line_end) {
    //1. 先限制行号,再根据该行长度和allow_line_end限制列号
    //2. 用新位置更新上下移动时的目标显示列
    //3. 调整视口,保证光标可见
    if (buffer.GetLineCount() == 0) {
        position.row_ = 0;
    } else if ( position.row_ >= buffer.GetLineCount()) {
        position.row_ = buffer.GetLineCount() - 1;
    }

    const std::string& line = buffer.GetLineAt(position.row_);
    std::size_t max_column = 0;
    if (!line.empty()) {
        max_column = allow_line_end ? line.size() : line.size() - 1;
    }

    const size_t new_column = std::min(position.column_, max_column);
    cursor_.row_ = position.row_;
    cursor_.column_ = new_column;
    desired_column_ = BufferColumnToRenderColumn(line, new_column);

    EnsureCursorVisible(buffer);
}

void Window::ClampCursor(const Buffer& buffer) {
    //竖直移动后可能落在“行尾之后”的列上(Normal模式不允许),这里统一钳制
    if (buffer.GetLineCount() == 0) {
        cursor_ = Position{0, 0};
        return;
    }
    if (cursor_.row_ >= buffer.GetLineCount()) {
        cursor_.row_ = buffer.GetLineCount() - 1;
    }
    const std::string& line = buffer.GetLineAt(cursor_.row_);
    const std::size_t max_column = line.empty() ? 0 : line.size() - 1;
    if (cursor_.column_ > max_column) {
        cursor_.column_ = max_column;
    }
}



void Window::MoveLeft(const Buffer& buffer, std::size_t count) {
    //向左移动count个字符,最多到行首,并更新目标显示列
    if (buffer.GetLineCount() == 0) return;

    std::size_t new_column = cursor_.column_ >= count ? cursor_.column_ - count : 0;

    Position target_position{cursor_.row_, new_column};
    SetCursor(buffer, target_position, false);
}

void Window::MoveRight(const Buffer& buffer, std::size_t count) {
    //向右移动count个字符,最多到最后一个字符,并更新目标显示列
    if(buffer.GetLineCount() == 0) return;

    const std::string& line = buffer.GetLineAt(cursor_.row_);
    std::size_t max_column = line.empty() ? 0 : line.size() - 1;

    std::size_t free_space = cursor_.column_ < max_column ? max_column - cursor_.column_ : 0;
    std::size_t new_column = cursor_.column_ + std::min(count, free_space);

    Position target_position{cursor_.row_, new_column};
    SetCursor(buffer, target_position, false);
}


void Window::MoveUp(const Buffer& buffer, std::size_t count) {
    //先算目标行,最多到第一行,再将期望的显示列换算成目标行的字符下标
    //经过短行时*不要更新desired_column_*,这样继续移动到长行时能回到原来的列
    if (buffer.GetLineCount() == 0) return;
    if (count == 0) return;

    std::size_t target_row = cursor_.row_ >= count ? cursor_.row_ - count : 0;
    if (target_row == cursor_.row_) return; //没有移动

    const std::string& target_line = buffer.GetLineAt(target_row);
    std::size_t target_column = RenderColumnToBufferColumn(target_line, desired_column_);
    cursor_.row_ = target_row;
    cursor_.column_ = target_column;
    EnsureCursorVisible(buffer);
}

void Window::MoveDown(const Buffer& buffer, std::size_t count) {
    //先算目标行,最多到最后一行,再根据desired_column_寻找目标字符
    //与向上移动一样,保留期望显示列
    if (buffer.GetLineCount() == 0) return;
    if (count == 0) return;

    std::size_t max_row = buffer.GetLineCount() - 1;
    std::size_t target_row = std::min(cursor_.row_ + count, max_row);

    if (target_row == cursor_.row_) return; //没有移动
    const std::string& target_line = buffer.GetLineAt(target_row);
    std::size_t target_column = RenderColumnToBufferColumn(target_line, desired_column_);
    cursor_.row_ = target_row;
    cursor_.column_ = target_column;
    EnsureCursorVisible(buffer);
}

std::size_t Window::MaxTop(const Buffer& buffer) const {
    //滚动可以把最后一行放到屏幕顶部,下面显示~
    if (buffer.GetLineCount() == 0) {
        return 0;
    }
    return buffer.GetLineCount() - 1;
}

void Window::ScrollToTop(const Buffer& buffer) {
    viewport_.top_ = std::min(cursor_.row_, MaxTop(buffer));
    EnsureCursorVisible(buffer);
}

void Window::ScrollToCenter(const Buffer& buffer) {
    const std::size_t half = viewport_.rows_ / 2;
    std::size_t top = cursor_.row_ > half ? cursor_.row_ - half : 0;
    viewport_.top_ = std::min(top, MaxTop(buffer));
    EnsureCursorVisible(buffer);
}

void Window::ScrollToBottom(const Buffer& buffer) {
    std::size_t top = 0;
    if (cursor_.row_ + 1 >= viewport_.rows_) {
        top = cursor_.row_ + 1 - viewport_.rows_;
    }
    viewport_.top_ = std::min(top, MaxTop(buffer));
    EnsureCursorVisible(buffer);
}

void Window::ScrollDownLines(const Buffer& buffer, std::size_t count) {
    if (count == 0) return;
    const std::size_t max_top = MaxTop(buffer);
    if (viewport_.top_ >= max_top) return;
    const std::size_t new_top = std::min(viewport_.top_ + count, max_top);
    if (cursor_.row_ < new_top) {
        cursor_.row_ = new_top;
    }
    viewport_.top_ = new_top;
    ClampCursor(buffer);
    EnsureCursorVisible(buffer);
}

void Window::ScrollUpLines(const Buffer& buffer, std::size_t count) {
    if (count == 0) return;
    if (viewport_.top_ == 0) return;
    const std::size_t new_top = viewport_.top_ > count ? viewport_.top_ - count : 0;
    if (viewport_.rows_ > 0 && cursor_.row_ >= new_top + viewport_.rows_) {
        cursor_.row_ = new_top + viewport_.rows_ - 1;
    }
    viewport_.top_ = new_top;
    ClampCursor(buffer);
    EnsureCursorVisible(buffer);
}

void Window::ScrollHalfDown(const Buffer& buffer, std::optional<std::size_t> count) {
    std::size_t amount = count.value_or(viewport_.rows_ / 2);
    if (amount == 0) amount = 1;
    const std::size_t max_top = MaxTop(buffer);
    viewport_.top_ = std::min(viewport_.top_ + amount, max_top);
    const std::size_t last_row = buffer.GetLineCount() - 1;
    cursor_.row_ = std::min(cursor_.row_ + amount, last_row);
    if (cursor_.row_ < viewport_.top_) {
        cursor_.row_ = viewport_.top_;
    }
    ClampCursor(buffer);
    EnsureCursorVisible(buffer);
}

void Window::ScrollHalfUp(const Buffer& buffer, std::optional<std::size_t> count) {
    std::size_t amount = count.value_or(viewport_.rows_ / 2);
    if (amount == 0) amount = 1;
    viewport_.top_ = viewport_.top_ > amount ? viewport_.top_ - amount : 0;
    cursor_.row_ = cursor_.row_ > amount ? cursor_.row_ - amount : 0;
    if (viewport_.rows_ > 0 && cursor_.row_ >= viewport_.top_ + viewport_.rows_) {
        cursor_.row_ = viewport_.top_ + viewport_.rows_ - 1;
    }
    ClampCursor(buffer);
    EnsureCursorVisible(buffer);
}

} // namespace sjtu
