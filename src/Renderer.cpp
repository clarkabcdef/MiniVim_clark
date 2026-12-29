#include "Renderer.hpp"

#include <algorithm>
#include <utility>

#include "TextLayout.hpp"

namespace sjtu {

//我们在Render中保留了所有需要用到控制序列的部分逻辑,你不应该修改它们.
//啥是控制序列?它们是嵌入在文本流中的“指令”,告诉终端执行特定操作(比如移动光标、改变文字颜色、清屏或清除行内容).
namespace {

void AppendClearedLine(std::string& frame, std::string_view contents, std::size_t width, bool newline) {
    //追加不超过width列的显示内容,再用ESC[K清除这一行余下的旧内容
    //需要换行时同时输出回车和换行,因为raw模式关闭了终端的自动输出转换
    //你在生成帧的时候生成每一行都应该调用这个函数
    frame.append(contents.substr(0, width));
    frame += "\x1b[K";
    if (newline) {
        frame += "\r\n";
    }
}

std::string CursorSequence(std::size_t row, std::size_t column) {
    //生成定位光标的ANSI转义序列,这里接收的行列都从1开始
    return "\x1b[" + std::to_string(row) + ';' + std::to_string(column) + 'H';
}

//可视模式的一行:Vim的Visual用“前景0+背景248”的索引色,
//光标所在格用默认颜色重绘(终端光标盖住它);行尾换行格和空行分隔格也要涂色
void AppendVisualLine(std::string& frame, const std::string& display, std::size_t left,
                      std::size_t width, std::size_t selected_begin, std::size_t selected_end,
                      bool newline_selected, std::size_t cursor_begin, std::size_t cursor_end,
                      bool cursor_is_newline) {
    bool highlighted = false;
    auto set_highlight = [&frame, &highlighted](bool want) {
        if (want == highlighted) {
            return;
        }
        highlighted = want;
        if (want) {
            frame += "\x1b[38;5;0m\x1b[48;5;248m";
        } else {
            frame += "\x1b[39m\x1b[49m";
        }
    };

    for (std::size_t screen_column = 0; screen_column < width; ++screen_column) {
        const std::size_t display_column = left + screen_column;
        const char value = display_column < display.size() ? display[display_column] : ' ';
        bool selected = display_column >= selected_begin && display_column < selected_end;
        if (newline_selected && display_column == display.size()) {
            selected = true;
        }
        if (selected && cursor_is_newline && display_column == display.size()) {
            selected = false;
        }
        if (selected && display_column >= cursor_begin && display_column < cursor_end) {
            selected = false;
        }
        set_highlight(selected);
        frame.push_back(value);
    }
    set_highlight(false);
    frame += "\x1b[K\r\n";
}

}

std::string Renderer::Render(const Buffer& buffer, const Window& window, const RenderState& state) const {
    //1. 隐藏光标并回到屏幕左上角,开始拼接新的一帧(一帧就是一个长string)
    //2. 按视口逐行取Buffer内容,展开Tab后再横向截取;超出文件的行显示~
    //3. 绘制底部一行,优先显示命令行,其次是提示信息,最后是Insert模式标记
    //4. 根据当前模式计算光标的屏幕位置,追加定位序列并重新显示光标
    //你应该区分我们的Cursor光标(它代表当前用户在修改文件的哪个位置)和终端显示的白色亮条,白色亮条在屏幕中的位置是由光标位置和视口位置计算的
    auto& viewport = window.GetViewport();
    auto width = std::max<std::size_t>(viewport.columns_, 1);

    std::string frame;
    frame.reserve((viewport.rows_ + 1) * (width + 8));
    frame += "\x1b[?25l";
    frame += "\x1b[H";

    const bool visual = state.mode_ == Mode::Visual;
    Position selection_begin = state.visual_anchor_;
    Position selection_end = window.GetCursor();
    if (selection_end.row_ < selection_begin.row_ ||
        (selection_end.row_ == selection_begin.row_ &&
         selection_end.column_ < selection_begin.column_)) {
        std::swap(selection_begin, selection_end);
    }

    bool nontext_colored = false;
    std::size_t screen_row = 0;
    std::size_t buffer_row = viewport.top_;
    while (screen_row < viewport.rows_ && buffer_row < buffer.GetLineCount()) {
        //这里是提示2中的部分
        if (!visual) {
            if (nontext_colored) {
                frame += "\x1b[39m";
                nontext_colored = false;
            }
            //Advanced按Vim的wrap行为折行显示:超过屏幕宽度的部分折到后续屏幕行
            std::string display_line = ExpandForDisplay(buffer.GetLineAt(buffer_row));
            std::size_t chunks = (display_line.size() + width - 1) / width;
            if (chunks == 0) {
                chunks = 1; //空行也占一个屏幕行
            }
            for (std::size_t chunk = 0; chunk < chunks && screen_row < viewport.rows_; ++chunk) {
                const std::string visible = chunk * width < display_line.size()
                                                ? display_line.substr(chunk * width, width)
                                                : "";
                AppendClearedLine(frame, visible, width, true);
                ++screen_row;
            }
            ++buffer_row;
        } else {
            if (nontext_colored) {
                frame += "\x1b[39m";
                nontext_colored = false;
            }
            //可视模式:算出这一行里被选中的字符区间(闭区间),再换算成显示列
            const std::string& line = buffer.GetLineAt(buffer_row);
            const std::string display_line = ExpandForDisplay(line);
            const std::size_t line_length = line.size();
            const bool row_in_selection =
                buffer_row >= selection_begin.row_ && buffer_row <= selection_end.row_;

            std::size_t first_column = 0;
            std::size_t last_column = 0;
            bool any_character = false;
            if (row_in_selection) {
                if (selection_begin.row_ == selection_end.row_) {
                    first_column = selection_begin.column_;
                    last_column = selection_end.column_;
                } else if (buffer_row == selection_begin.row_) {
                    first_column = selection_begin.column_;
                    last_column = line_length == 0 ? 0 : line_length - 1;
                } else if (buffer_row == selection_end.row_) {
                    first_column = 0;
                    last_column = selection_end.column_;
                } else {
                    first_column = 0;
                    last_column = line_length == 0 ? 0 : line_length - 1;
                }
                if (line_length > 0) {
                    first_column = std::min(first_column, line_length - 1);
                    last_column = std::min(last_column, line_length - 1);
                    any_character = true;
                }
            }

            const std::size_t selected_begin =
                any_character ? BufferColumnToRenderColumn(line, first_column) : 0;
            const std::size_t selected_end =
                any_character ? BufferColumnToRenderColumn(line, last_column + 1) : 0;
            bool newline_selected = false;
            if (row_in_selection) {
                if (buffer_row < selection_end.row_) {
                    newline_selected = true; //选区延续到下一行,行尾换行格也选中
                } else if (line_length == 0) {
                    newline_selected = true; //空行用它的分隔格表示
                }
            }

            //光标所在的那一格用默认颜色重绘:Vim把选区整段涂色,但终端光标
            //盖住的那一列不涂;光标停在Tab上时只盖住Tab的最后一格
            const Position cursor_position = window.GetCursor();
            std::size_t cursor_begin = static_cast<std::size_t>(-1);
            std::size_t cursor_end = 0;
            bool cursor_is_newline = false;
            if (buffer_row == cursor_position.row_) {
                if (line_length == 0) {
                    cursor_is_newline = true;
                } else if (cursor_position.column_ < line_length) {
                    if (line[cursor_position.column_] == '\t') {
                        const std::size_t tab_end =
                            BufferColumnToRenderColumn(line, cursor_position.column_ + 1);
                        cursor_begin = tab_end > 0 ? tab_end - 1 : 0;
                        cursor_end = tab_end;
                    } else {
                        cursor_begin = BufferColumnToRenderColumn(line, cursor_position.column_);
                        cursor_end = cursor_begin + 1;
                    }
                }
            }

            AppendVisualLine(frame, display_line, viewport.left_, width, selected_begin,
                             selected_end, newline_selected, cursor_begin, cursor_end,
                             cursor_is_newline);
            ++screen_row;
            ++buffer_row;
        }
    }

    //缓冲区之外剩余的行填~
    while (screen_row < viewport.rows_) {
        //Advanced要求缓冲区之外的填充行用亮蓝色(~),索引色12;
        //连续~行共用颜色状态,Vim不会在每行末尾复位
        if (!nontext_colored) {
            frame += "\x1b[38;5;12m";
            nontext_colored = true;
        }
        frame += "~\x1b[K\r\n";
        ++screen_row;
    }

    if (nontext_colored) {
        frame += "\x1b[39m";
    }

    std::string bottom;
    if (state.mode_ == Mode::CommandLine) {
        bottom = std::string(1, state.command_prefix_) + state.command_;
    } else if (!state.message_.empty()) {
        bottom = state.message_;
    } else if (state.mode_ == Mode::Insert) {
        bottom = "-- INSERT --";
    } else if (state.mode_ == Mode::Visual) {
        bottom = "-- VISUAL --";
    }
    AppendClearedLine(frame, bottom, width, false);
    //这里是提示3中的部分
    //我们只会在CommandMode的时候检查一下底部的命令内容,在NormalMode不会看底部,所以message你可以随意写

    //计算光标位置
    std::size_t cursor_row = 1;
    std::size_t cursor_column = 1;

    Position cursor = window.GetCursor();

    if (state.mode_ == Mode::CommandLine) {
        //CommandLine 模式：光标在最后一行，列号为 1 加上已输入命令长度 + 1
        cursor_row = viewport.rows_ + 1;
        cursor_column = state.command_.size() + 2;
    } else {
        //普通模式和插入模式:折行显示后,光标屏幕行 = 上方各行占用的屏幕行数 + 本行内部折行偏移
        if (cursor.row_ >= viewport.top_ && cursor.row_ < buffer.GetLineCount()) {
            std::size_t screen_offset = 0;
            for (std::size_t row = viewport.top_; row < cursor.row_; ++row) {
                screen_offset += ScreenRowsForLine(buffer.GetLineAt(row), width);
            }

            //将Buffer中的字符下标转换为屏幕显示列
            const std::string& line = buffer.GetLineAt(cursor.row_);
            std::size_t screen_column = BufferColumnToRenderColumn(line, cursor.column_);
            //Tab占多列时,Vim把光标画在Tab的最后一格
            if (cursor.column_ < line.size() && line[cursor.column_] == '\t') {
                const std::size_t tab_end = BufferColumnToRenderColumn(line, cursor.column_ + 1);
                screen_column = tab_end > 0 ? tab_end - 1 : 0;
            }

            screen_offset += screen_column / width;
            cursor_row = screen_offset + 1;
            cursor_column = screen_column % width + 1;
        }
    }

    //防止坐标越界
    cursor_row = std::min(cursor_row, viewport.rows_ + 1);
    cursor_column = std::min(cursor_column, width);

    frame += CursorSequence(cursor_row, cursor_column);
    frame += "\x1b[?25h";
    return frame;
}

std::string Renderer::ExpandForDisplay(std::string_view line) {
    //从左到右扫描buffer中一整行的实际内容,并扩展到render应该输出的视图
    //你应该在Render中调用这个函数,并把函数返回的结果按照视口剪切用于Render的某些行
    std::string display;
    std::size_t column = 0;
    for (char ch : line) {
        if (ch == '\t') {
            std::size_t spaces = tabStop - (column % tabStop);
            display.append(spaces, ' ');
            column += spaces;
        } else {
            display.push_back(ch);
            ++column;
        }
    }
    return display;
}
} // namespace sjtu
