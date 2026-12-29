/*
Window.hpp
Window保存光标位置和正文的可见区域,根据Buffer的行数和行长限制移动范围.
移动只改变*光标和视口*,文件内容的修改由Buffer完成.
*/
#ifndef MINIVIM_WINDOW_HPP
#define MINIVIM_WINDOW_HPP

#include <cstddef>
#include <optional>

#include "Buffer.hpp"
#include "Types.hpp"


namespace sjtu {

class Window {

public:
    void Resize(ScreenSize terminal_size);

    //count为nullopt表示用户没有输入计数;具体落点由Motions模块计算
    void ApplyMotion(const Buffer& buffer, Motion motion, std::optional<std::size_t> count = std::nullopt);

    void EnsureCursorVisible(const Buffer& buffer);

    //allow_line_end为true时允许停在最后一个字符之后,供插入模式使用
    void SetCursor(const Buffer& buffer, Position position, bool allow_line_end);//设置光标到指定位置
    const Position& GetCursor() const ;//获取当前光标位置
    const Viewport& GetViewport() const ;//起始行，起始列等滚动偏移信息

    //滚动命令
    void ScrollToTop(const Buffer& buffer);
    void ScrollToCenter(const Buffer& buffer);
    void ScrollToBottom(const Buffer& buffer);
    void ScrollDownLines(const Buffer& buffer, std::size_t count);
    void ScrollUpLines(const Buffer& buffer, std::size_t count);
    void ScrollHalfDown(const Buffer& buffer, std::optional<std::size_t> count);
    void ScrollHalfUp(const Buffer& buffer, std::optional<std::size_t> count);

private:
    void MoveLeft(const Buffer& buffer, size_t count);
    void MoveRight(const Buffer& buffer, size_t count);
    void MoveUp(const Buffer& buffer, size_t count);
    void MoveDown(const Buffer& buffer, size_t count);
    void ClampCursor(const Buffer& buffer);
    std::size_t MaxTop(const Buffer& buffer) const;

    Position cursor_{}; //Buffer中的光标位置
    Viewport viewport_{}; //正文可见区域及其滚动偏移
    size_t desired_column_{0}; //上下移动时希望保持的显示列,经过短行时也保留这个目标
};

} // namespace sjtu

#endif // MINIVIM_WINDOW_HPP
