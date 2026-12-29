#include "Editor.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <utility>

#include "Motions.hpp"
#include "TextLayout.hpp"

namespace sjtu {

namespace {
// 匿名namespace,提供了只给当前文件使用的辅助函数

std::string Trim(std::string value) {
    std::size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(begin, end - begin);
}

// 判断是否为ASCII可打印字符,Tab由插入模式另外处理
bool IsPrintable(char value) { return value >= 0x20U && value < 0x7FU; }

//把插入位置沿着一段文本向前推进,用于粘贴后定位光标
Position AdvancePosition(Position position, const std::string& text) {
    for (char value : text) {
        if (value == '\n') {
            ++position.row_;
            position.column_ = 0;
        } else {
            ++position.column_;
        }
    }
    return position;
}

} // namespace

Editor::Editor(const std::filesystem::path& path) : buffer_(path), terminal_() {}

void Editor::Run() {
    while (running_) {
        RefreshScreen();
        ProcessKey(terminal_.ReadKey());
    }
    terminal_.ClearScreen();
}

bool Editor::IsRunning() const noexcept { return running_; }

void Editor::RefreshScreen() {
    window_.Resize(terminal_.GetScreenSize());
    window_.EnsureCursorVisible(buffer_);

    RenderState state{mode_, command_, message_, visual_anchor_, GetCommandPrefix()};
    terminal_.WriteOutput(renderer_.Render(buffer_, window_, state));
}

void Editor::ProcessKey(KeyEvent key) {
    if (key.IsControl('q')) {
        running_ = false;
        return;
    }

    if (recording_) {
        //录制期间按 q 结束录制;但 q 作为 r 的参数等未完成命令的一部分时要原样记录
        if (mode_ == Mode::Normal && key.IsCharacter('q') && !normal_parser_.HasPending()) {
            StopMacro();
            return;
        }
        recorded_keys_.push_back(key);
    }

    switch (mode_) {
    case Mode::Insert:
        HandleInsert(key);
        return;
    case Mode::CommandLine:
        HandleCommandLine(key);
        return;
    case Mode::Visual:
        HandleVisual(key);
        return;
    case Mode::Normal:
        HandleNormal(key);
        return;
    }
}

void Editor::HandleNormal(KeyEvent key) {
    message_.clear();
    if (command_keys_.empty()) {
        command_change_base_ = buffer_.GetChangeCount();
        command_start_lines_ = buffer_.GetLines();
    }
    command_keys_.push_back(key);

    const EditorAction action = normal_parser_.Feed(key);
    Execute(action);

    if (normal_parser_.HasPending()) {
        return;
    }
    if (mode_ == Mode::Insert) {
        //插入模式要等Esc才算一条完整命令
        return;
    }
    if (mode_ == Mode::Visual) {
        //可视模式里的移动/操作要连同上一个v一起记录,等操作符执行完再落账
        return;
    }
    FinishCommand();
}

void Editor::HandleVisual(KeyEvent key) {
    message_.clear();
    if (key.code_ == KeyCode::Escape) {
        normal_parser_.Reset();
        LeaveVisual();
        command_keys_.clear();
        EndChange();
        return;
    }
    if (command_keys_.empty()) {
        command_change_base_ = buffer_.GetChangeCount();
        command_start_lines_ = buffer_.GetLines();
    }
    command_keys_.push_back(key);

    const EditorAction action = normal_parser_.Feed(key);
    if (action.kind_ == ActionKind::ExitVisual) {
        LeaveVisual();
        FinishCommand();
        return;
    }
    Execute(action);

    if (mode_ == Mode::Insert) {
        return;
    }
    if (mode_ == Mode::Visual) {
        //还在可视模式里移动,命令没有结束,继续积累按键
        return;
    }
    if (normal_parser_.HasPending()) {
        return;
    }
    FinishCommand();
}

void Editor::Execute(const EditorAction& action) {
    switch (action.kind_) {
    case ActionKind::None:
    case ActionKind::Escape:
        return;
    case ActionKind::Move:
        if (action.motion_.has_value()) {
            window_.ApplyMotion(buffer_, *action.motion_, action.count_);
        }
        return;
    case ActionKind::Operator:
        ApplyOperator(action);
        return;
    case ActionKind::InsertBefore:
    case ActionKind::InsertAfter:
    case ActionKind::InsertAtLineStart:
    case ActionKind::InsertAtLineEnd:
    case ActionKind::InsertLineBelow:
    case ActionKind::InsertLineAbove:
        BeginInsertCommand(action);
        return;
    case ActionKind::EnterCommandLine:
        if (mode_ == Mode::Visual) {
            LeaveVisual();
        }
        searching_ = false;
        mode_ = Mode::CommandLine;
        command_.clear();
        message_.clear();
        return;
    case ActionKind::EnterSearch:
        if (mode_ == Mode::Visual) {
            LeaveVisual();
        }
        searching_ = true;
        search_prefix_ = action.character_.value_or('/');
        search_count_ = action.count_.value_or(1);
        mode_ = Mode::CommandLine;
        command_.clear();
        message_.clear();
        return;
    case ActionKind::NextSearch:
        if (!search_pattern_.empty()) {
            SearchFromCursor(search_direction_, search_pattern_, action.count_.value_or(1));
        }
        return;
    case ActionKind::PreviousSearch:
        if (!search_pattern_.empty()) {
            const char direction = search_direction_ == '/' ? '?' : '/';
            SearchFromCursor(direction, search_pattern_, action.count_.value_or(1));
        }
        return;
    case ActionKind::ScrollTop:
        window_.ScrollToTop(buffer_);
        return;
    case ActionKind::ScrollCenter:
        window_.ScrollToCenter(buffer_);
        return;
    case ActionKind::ScrollBottom:
        window_.ScrollToBottom(buffer_);
        return;
    case ActionKind::ScrollDownLine:
        window_.ScrollDownLines(buffer_, action.count_.value_or(1));
        return;
    case ActionKind::ScrollUpLine:
        window_.ScrollUpLines(buffer_, action.count_.value_or(1));
        return;
    case ActionKind::ScrollHalfDown:
        window_.ScrollHalfDown(buffer_, action.count_);
        return;
    case ActionKind::ScrollHalfUp:
        window_.ScrollHalfUp(buffer_, action.count_);
        return;
    case ActionKind::StartMacro:
        if (action.character_.has_value()) {
            StartMacro(*action.character_);
        }
        return;
    case ActionKind::PlayMacro:
        if (action.character_.has_value()) {
            PlayMacro(*action.character_, action.count_.value_or(1));
        }
        return;
    case ActionKind::PlayLastMacro:
        if (last_recorded_register_ != 0) {
            PlayMacro(last_recorded_register_, action.count_.value_or(1));
        }
        return;
    case ActionKind::EnterVisual:
        EnterVisual();
        return;
    case ActionKind::ExitVisual:
        LeaveVisual();
        return;
    case ActionKind::DeleteChar:
        DeleteCharacters(action.count_.value_or(1), false, action.register_);
        return;
    case ActionKind::DeleteCharBefore:
        DeleteCharacters(action.count_.value_or(1), true, action.register_);
        return;
    case ActionKind::ReplaceCharacter:
        ReplaceCharacters(action.character_.value_or(' '), action.count_.value_or(1));
        return;
    case ActionKind::PasteAfter:
        Paste(action.count_.value_or(1), true, action.register_);
        return;
    case ActionKind::PasteBefore:
        Paste(action.count_.value_or(1), false, action.register_);
        return;
    case ActionKind::JoinLines:
        JoinLines(action.count_.value_or(2));
        return;
    case ActionKind::ToggleCase:
        if (mode_ == Mode::Visual) {
            const TextRange range = RangeForVisual(action.count_.value_or(1));
            LeaveVisual();
            ToggleCaseRange(range);
        } else {
            ToggleCaseNormal(action.count_.value_or(1));
        }
        return;
    case ActionKind::Undo:
        suppress_record_ = true;
        Undo(action.count_.value_or(1));
        return;
    case ActionKind::Redo:
        suppress_record_ = true;
        Redo(action.count_.value_or(1));
        return;
    case ActionKind::UndoLine:
        suppress_record_ = true;
        UndoLineChange();
        return;
    case ActionKind::RepeatLastChange:
        repeat_running_ = true;
        RepeatLastChange(action.count_);
        return;
    case ActionKind::SetMark:
        if (action.character_.has_value()) {
            marks_[*action.character_] = window_.GetCursor();
        }
        return;
    case ActionKind::GotoMark:
        if (action.character_.has_value()) {
            const auto iterator = marks_.find(*action.character_);
            if (iterator != marks_.end()) {
                PlaceCursor(iterator->second);
            }
        }
        return;
    }
}



void Editor::BeginInsertCommand(const EditorAction& action) {
    if (mode_ == Mode::Visual) {
        LeaveVisual();
    }
    const std::size_t count = action.count_.value_or(1);
    const Position cursor = window_.GetCursor();
    const std::string line = buffer_.GetLineAt(cursor.row_);

    switch (action.kind_) {
    case ActionKind::InsertBefore:
        BeginChange();
        EnterInsert(cursor, action.kind_, count);
        return;
    case ActionKind::InsertAfter: {
        BeginChange();
        Position position = cursor;
        if (!line.empty() && position.column_ < line.size()) {
            ++position.column_;
        }
        EnterInsert(position, action.kind_, count);
        return;
    }
    case ActionKind::InsertAtLineStart:
        BeginChange();
        EnterInsert(Position{cursor.row_, FirstNonBlankColumn(line)}, action.kind_, count);
        return;
    case ActionKind::InsertAtLineEnd:
        BeginChange();
        EnterInsert(Position{cursor.row_, line.size()}, action.kind_, count);
        return;
    case ActionKind::InsertLineBelow:
        BeginChange();
        buffer_.InsertLine(cursor.row_ + 1, "");
        ShiftMarksForInsertedLines(cursor.row_ + 1, 1);
        EnterInsert(Position{cursor.row_ + 1, 0}, action.kind_, count);
        return;
    case ActionKind::InsertLineAbove:
        BeginChange();
        buffer_.InsertLine(cursor.row_, "");
        ShiftMarksForInsertedLines(cursor.row_, 1);
        EnterInsert(Position{cursor.row_, 0}, action.kind_, count);
        return;
    default:
        return;
    }
}

void Editor::EnterInsert(Position position, ActionKind kind, std::size_t count) {
    mode_ = Mode::Insert;
    message_.clear();
    insert_keys_.clear();
    insert_kind_ = kind;
    insert_count_ = count == 0 ? 1 : count;
    insert_change_base_ = buffer_.GetChangeCount();
    pending_undo_cursor_ = position;
    window_.SetCursor(buffer_, position, true);
}

void Editor::LeaveInsert() {
    Position position = window_.GetCursor();
    if (position.column_ > 0) {
        --position.column_;
    }
    mode_ = Mode::Normal;
    window_.SetCursor(buffer_, position, false);
}

void Editor::HandleInsert(KeyEvent key) {
    if (replay_depth_ == 0) {
        command_keys_.push_back(key);
    }

    if (key.code_ == KeyCode::Escape) {
        LeaveInsert();
        if (insert_count_ > 1) {
            ReplayInsertSession();
        }
        FinishCommand();
        return;
    }

    //插入键始终记录:. 重放时也要靠它完成“插入计数”的块重放
    insert_keys_.push_back(key);

    Position position = window_.GetCursor();

    if (key.code_ == KeyCode::Enter) {
        AdjustMarksForSplit(position.row_, position.column_);
        buffer_.SplitLine(position.row_, position.column_);
        position.row_++;
        position.column_ = 0;
        window_.SetCursor(buffer_, position, true);
        return;
    }

    if (key.code_ == KeyCode::Backspace) {
        if (position.column_ > 0) {
            buffer_.EraseCharacter(position.row_, position.column_ - 1);
            --position.column_;
            window_.SetCursor(buffer_, position, true);
        } else if (position.row_ > 0) {
            const std::size_t previous_row = position.row_ - 1;
            const std::size_t previous_line_length = buffer_.GetLineAt(previous_row).size();

            AdjustMarksForJoin(previous_row, previous_line_length);
            buffer_.JoinLine(previous_row);
            position.row_ = previous_row;
            position.column_ = previous_line_length;
            window_.SetCursor(buffer_, position, true);
        }
        return;
    }

    if (key.code_ == KeyCode::Delete) {
        //插入模式的Del:删光标下的字符;在行末则把下一行接上来
        const std::string& line = buffer_.GetLineAt(position.row_);
        if (position.column_ < line.size()) {
            buffer_.EraseCharacter(position.row_, position.column_);
        } else if (position.row_ + 1 < buffer_.GetLineCount()) {
            buffer_.JoinLine(position.row_);
        }
        window_.SetCursor(buffer_, position, true);
        return;
    }

    if (key.code_ == KeyCode::Character) {
        const char value = key.value_;
        if (value == '\t' || IsPrintable(value)) {
            buffer_.InsertCharacter(position.row_, position.column_, value);
            ++position.column_;
            window_.SetCursor(buffer_, position, true);
        }
    }
}

void Editor::ReplayInsertSession() {
    const std::vector<KeyEvent> keys = insert_keys_;
    const std::size_t times = insert_count_;
    insert_count_ = 1;
    ++replay_depth_;

    for (std::size_t i = 1; i < times; ++i) {
        Position anchor;
        const Position cursor = window_.GetCursor();
        if (insert_kind_ == ActionKind::InsertLineBelow) {
            buffer_.InsertLine(cursor.row_ + 1, "");
            ShiftMarksForInsertedLines(cursor.row_ + 1, 1);
            anchor = Position{cursor.row_ + 1, 0};
        } else if (insert_kind_ == ActionKind::InsertLineAbove) {
            buffer_.InsertLine(cursor.row_, "");
            ShiftMarksForInsertedLines(cursor.row_, 1);
            anchor = Position{cursor.row_, 0};
        } else {
            anchor = Position{cursor.row_, cursor.column_ + 1};
        }
        window_.SetCursor(buffer_, anchor, true);
        mode_ = Mode::Insert;
        for (const KeyEvent& key : keys) {
            HandleInsert(key);
        }
        LeaveInsert();
    }

    //多个O是向上逐行插入的,重放结束后光标停在最上面一行;
    //Vim的计数O最终停靠在最靠近原行的那一条插入行上
    if (insert_kind_ == ActionKind::InsertLineAbove && times > 1) {
        Position cursor = window_.GetCursor();
        cursor.row_ += times - 1;
        window_.SetCursor(buffer_, cursor, false);
    }

    --replay_depth_;
}



void Editor::HandleCommandLine(KeyEvent key) {
    if (key.code_ == KeyCode::Escape) {
        if (searching_) {
            searching_ = false;
            command_.clear();
            mode_ = Mode::Normal;
        } else {
            LeaveCommandLine();
        }
        return;
    }
    if (key.code_ == KeyCode::Enter) {
        if (searching_) {
            ExecuteSearchPrompt();
        } else {
            ExecuteCommandLine();
        }
        return;
    }
    if (key.code_ == KeyCode::Backspace || key.code_ == KeyCode::Delete) {
        if (!command_.empty()) {
            command_.pop_back();
        }
        return;
    }
    if (key.code_ == KeyCode::Character && IsPrintable(key.value_)) {
        command_.push_back(key.value_);
    }
}

void Editor::ExecuteCommandLine() {
    const std::string trimmed_command = Trim(command_);
    if (trimmed_command.empty()) {
        LeaveCommandLine();
        return;
    }

    const std::size_t separator = trimmed_command.find_first_of(" \t");
    const std::string command_name =
        (separator == std::string::npos) ? trimmed_command : trimmed_command.substr(0, separator);
    const std::string command_argument =
        (separator == std::string::npos) ? "" : Trim(trimmed_command.substr(separator + 1));

    if (command_name == "w" || command_name == "w!" || command_name == "wq" ||
        command_name == "wq!") {
        bool success = false;
        if (command_argument.empty()) {
            success = SaveBuffer();
        } else {
            success = SaveBuffer(std::filesystem::path(command_argument));
        }

        if (success && (command_name == "wq" || command_name == "wq!")) {
            running_ = false;
        }
        LeaveCommandLine();
        return;
    }

    if (command_name == "q" || command_name == "quit") {
        if (buffer_.IsModified()) {
            message_ = "File has changed. Use :wq to save and quit.";
            LeaveCommandLine();
        } else {
            running_ = false;
        }
        return;
    }

    if (command_name == "q!" || command_name == "quit!") {
        running_ = false;
        return;
    }

    message_ = "Unknown command: " + command_name;
    LeaveCommandLine();
}

void Editor::LeaveCommandLine() {
    mode_ = Mode::Normal;
    searching_ = false;
    command_.clear();
}

void Editor::ExecuteSearchPrompt() {
    const std::string pattern = command_;
    const char direction = search_prefix_;

    searching_ = false;
    mode_ = Mode::Normal;
    command_.clear();

    if (pattern.empty()) {
        if (search_pattern_.empty()) {
            return; //没有旧串,失败
        }
    } else {
        search_pattern_ = pattern;
    }
    search_direction_ = direction;
    SearchFromCursor(direction, search_pattern_, search_count_);
    search_count_ = 1;
}

bool Editor::SearchFromCursor(char direction, const std::string& pattern, std::size_t count) {
    if (pattern.empty() || count == 0) {
        return false;
    }

    //收集所有可重叠的字面匹配起点
    std::vector<Position> matches;
    for (std::size_t row = 0; row < buffer_.GetLineCount(); ++row) {
        const std::string& line = buffer_.GetLineAt(row);
        if (line.size() < pattern.size()) {
            continue;
        }
        for (std::size_t column = 0; column + pattern.size() <= line.size(); ++column) {
            if (line.compare(column, pattern.size(), pattern) == 0) {
                matches.push_back(Position{row, column});
            }
        }
    }
    if (matches.empty()) {
        return false; //失败时不动光标/视口
    }

    const auto before = [](const Position& a, const Position& b) {
        return a.row_ < b.row_ || (a.row_ == b.row_ && a.column_ < b.column_);
    };
    const Position cursor = window_.GetCursor();
    const std::size_t total = matches.size();

    std::size_t start = 0;
    if (direction == '/') {
        std::size_t index = 0;
        while (index < total && !before(cursor, matches[index])) {
            ++index;
        }
        start = index < total ? index : 0;
    } else {
        std::size_t index = total;
        while (index > 0 && !before(matches[index - 1], cursor)) {
            --index;
        }
        start = index > 0 ? index - 1 : total - 1;
    }

    const std::size_t steps = (count - 1) % total;
    std::size_t target = 0;
    if (direction == '/') {
        target = (start + steps) % total;
    } else {
        target = (start + total - steps % total) % total;
    }

    PlaceCursor(matches[target]);
    return true;
}

bool Editor::SaveBuffer(const std::filesystem::path& path) {
    try {
        if (path.empty()) {
            buffer_.Save();
        } else {
            buffer_.SaveAs(path);
        }
    } catch (const std::exception& error) {
        message_ = error.what();
        return false;
    }

    const std::string written_name =
        path.empty() ? buffer_.GetDisplayName() : path.filename().string();
    message_ = "\"" + written_name + "\" " + std::to_string(buffer_.GetLineCount()) +
               " lines written";
    return true;
}



void Editor::EnterVisual() {
    mode_ = Mode::Visual;
    visual_anchor_ = window_.GetCursor();
    normal_parser_.SetVisualMode(true);
    message_.clear();
}

void Editor::LeaveVisual() {
    if (mode_ == Mode::Visual) {
        mode_ = Mode::Normal;
    }
    normal_parser_.SetVisualMode(false);
}



void Editor::ApplyOperator(const EditorAction& action) {
    if (!action.operation_.has_value()) {
        return;
    }
    const OperatorKind operation = *action.operation_;
    TextRange range;
    if (action.textobject_.has_value()) {
        textobject_invalid_ = false;
        range = RangeForTextObject(*action.textobject_, action.count_.value_or(1));
        if (textobject_invalid_) {
            return;
        }
        const bool empty = range.linewise_
                               ? range.end_.row_ <= range.begin_.row_
                               : (range.begin_.row_ == range.end_.row_ &&
                                  range.begin_.column_ >= range.end_.column_);
        if (empty && operation == OperatorKind::Change) {
            //空的文本对象执行 c:按空 Change 规则进入插入模式
            BeginChange();
            pending_undo_cursor_ = window_.GetCursor();
            mode_ = Mode::Insert;
            message_.clear();
            insert_keys_.clear();
            insert_kind_ = ActionKind::InsertBefore;
            insert_count_ = 1;
            insert_change_base_ = buffer_.GetChangeCount();
            window_.SetCursor(buffer_, window_.GetCursor(), true);
            return;
        }
    } else if (mode_ == Mode::Visual) {
        range = RangeForVisual(action.count_.value_or(1));
        LeaveVisual();
    } else {
        range = RangeForMotion(action);
    }
    ApplyOperatorToRange(operation, range, action.register_);
}

TextRange Editor::RangeForTextObject(TextObjectKind kind, std::size_t count) {
    const Position cursor = window_.GetCursor();
    auto make_range = [](Position begin, Position end) {
        TextRange range;
        range.begin_ = begin;
        range.end_ = end;
        range.linewise_ = false;
        return range;
    };
    auto fail = [this, cursor]() {
        textobject_invalid_ = true;
        TextRange range;
        range.begin_ = cursor;
        range.end_ = cursor;
        range.linewise_ = false;
        return range;
    };
    auto step_back = [this](Position position) {
        if (position.column_ > 0) {
            --position.column_;
            return position;
        }
        if (position.row_ > 0) {
            --position.row_;
            const std::string& line = buffer_.GetLineAt(position.row_);
            position.column_ = line.empty() ? 0 : line.size() - 1;
        }
        return position;
    };
    auto step_forward = [this](Position position) {
        const std::string& line = buffer_.GetLineAt(position.row_);
        if (position.column_ + 1 < line.size()) {
            ++position.column_;
            return position;
        }
        if (position.row_ + 1 < buffer_.GetLineCount()) {
            ++position.row_;
            position.column_ = 0;
        }
        return position;
    };
    auto char_at = [this](Position position) {
        const std::string& line = buffer_.GetLineAt(position.row_);
        return position.column_ < line.size() ? line[position.column_] : '\0';
    };
    auto same = [](Position a, Position b) {
        return a.row_ == b.row_ && a.column_ == b.column_;
    };

    // ---------- word / WORD ----------
    const bool is_word_object = kind == TextObjectKind::InnerWord ||
                                kind == TextObjectKind::AroundWord ||
                                kind == TextObjectKind::InnerBigWord ||
                                kind == TextObjectKind::AroundBigWord;
    if (is_word_object) {
        const bool inner = kind == TextObjectKind::InnerWord ||
                           kind == TextObjectKind::InnerBigWord;
        const bool big = kind == TextObjectKind::InnerBigWord ||
                         kind == TextObjectKind::AroundBigWord;
        const std::string& line = buffer_.GetLineAt(cursor.row_);
        if (line.empty()) {
            return make_range(cursor, cursor);
        }
        std::size_t column = std::min(cursor.column_, line.size() - 1);
        auto word_class = [big](char value) {
            if (value == ' ' || value == '\t') {
                return -1;
            }
            if (big) {
                return 0;
            }
            const unsigned char byte = static_cast<unsigned char>(value);
            return (std::isalnum(byte) != 0 || value == '_') ? 0 : 1;
        };

        const int cls = word_class(line[column]);
        std::size_t start = column;
        std::size_t end = column;
        while (start > 0 && word_class(line[start - 1]) == cls) {
            --start;
        }
        while (end + 1 < line.size() && word_class(line[end + 1]) == cls) {
            ++end;
        }

        if (cls >= 0) {
            if (inner) {
                //iw的count按“片段”扩展:word、空白各算一个对象
                std::size_t remaining = count > 0 ? count - 1 : 0;
                while (remaining > 0) {
                    const std::size_t next = end + 1;
                    if (next >= line.size()) {
                        break;
                    }
                    const int next_class = word_class(line[next]);
                    std::size_t next_end = next;
                    while (next_end + 1 < line.size() &&
                           word_class(line[next_end + 1]) == next_class) {
                        ++next_end;
                    }
                    end = next_end;
                    --remaining;
                }
            } else {
                std::size_t remaining = count > 0 ? count - 1 : 0;
                while (remaining > 0) {
                    std::size_t next = end + 1;
                    while (next < line.size() && word_class(line[next]) < 0) {
                        ++next;
                    }
                    if (next >= line.size()) {
                        break;
                    }
                    const int next_class = word_class(line[next]);
                    std::size_t next_end = next;
                    while (next_end + 1 < line.size() &&
                           word_class(line[next_end + 1]) == next_class) {
                        ++next_end;
                    }
                    end = next_end;
                    --remaining;
                }
                std::size_t next = end + 1;
                while (next < line.size() && word_class(line[next]) < 0) {
                    ++next;
                }
                if (next > end + 1) {
                    end = next - 1;
                } else {
                    std::size_t before = start;
                    while (before > 0 && word_class(line[before - 1]) < 0) {
                        --before;
                    }
                    start = before;
                }
            }
        } else {
            if (inner) {
                std::size_t remaining = count > 0 ? count - 1 : 0;
                while (remaining > 0) {
                    const std::size_t next = end + 1;
                    if (next >= line.size()) {
                        break;
                    }
                    const int next_class = word_class(line[next]);
                    std::size_t next_end = next;
                    while (next_end + 1 < line.size() &&
                           word_class(line[next_end + 1]) == next_class) {
                        ++next_end;
                    }
                    end = next_end;
                    --remaining;
                }
            } else {
                //aw在空白上:空白 + 后面的word
                std::size_t next = end + 1;
                while (next < line.size() && word_class(line[next]) < 0) {
                    ++next;
                }
                if (next < line.size()) {
                    const int next_class = word_class(line[next]);
                    std::size_t next_end = next;
                    while (next_end + 1 < line.size() &&
                           word_class(line[next_end + 1]) == next_class) {
                        ++next_end;
                    }
                    end = next_end;
                }
            }
        }
        return make_range(Position{cursor.row_, start}, Position{cursor.row_, end + 1});
    }

    // ---------- 括号 ----------
    char open = '\0';
    char close = '\0';
    switch (kind) {
    case TextObjectKind::InnerParen:
    case TextObjectKind::AroundParen:
        open = '(';
        close = ')';
        break;
    case TextObjectKind::InnerBracket:
    case TextObjectKind::AroundBracket:
        open = '[';
        close = ']';
        break;
    case TextObjectKind::InnerBrace:
    case TextObjectKind::AroundBrace:
        open = '{';
        close = '}';
        break;
    case TextObjectKind::InnerAngle:
    case TextObjectKind::AroundAngle:
        open = '<';
        close = '>';
        break;
    default:
        break;
    }
    if (open != '\0') {
        const bool inner = kind == TextObjectKind::InnerParen ||
                           kind == TextObjectKind::InnerBracket ||
                           kind == TextObjectKind::InnerBrace ||
                           kind == TextObjectKind::InnerAngle;
        std::size_t need = count == 0 ? 1 : count;

        Position position = cursor;
        int depth = 0;
        Position open_position{};
        bool found_open = false;
        while (true) {
            const char value = char_at(position);
            if (value == close) {
                ++depth;
            } else if (value == open) {
                if (depth == 0) {
                    if (need == 1) {
                        open_position = position;
                        found_open = true;
                        break;
                    }
                    --need;
                } else {
                    --depth;
                }
            }
            const Position previous = step_back(position);
            if (same(previous, position)) {
                break;
            }
            position = previous;
        }
        if (!found_open) {
            //不在任何块内:向后找下一个open
            Position scan = cursor;
            while (true) {
                if (char_at(scan) == open) {
                    open_position = scan;
                    found_open = true;
                    break;
                }
                const Position next = step_forward(scan);
                if (same(next, scan)) {
                    break;
                }
                scan = next;
            }
        }
        if (!found_open) {
            return fail();
        }

        Position close_position{};
        bool found_close = false;
        depth = 0;
        Position scan = step_forward(open_position);
        while (true) {
            const char value = char_at(scan);
            if (value == open) {
                ++depth;
            } else if (value == close) {
                if (depth == 0) {
                    close_position = scan;
                    found_close = true;
                    break;
                }
                --depth;
            }
            const Position next = step_forward(scan);
            if (same(next, scan)) {
                break;
            }
            scan = next;
        }
        if (!found_close) {
            return fail();
        }

        const Position inner_begin{open_position.row_, open_position.column_ + 1};
        if (inner_begin.row_ == close_position.row_ &&
            inner_begin.column_ >= close_position.column_) {
            return fail(); //空内含块()
        }
        if (inner) {
            return make_range(inner_begin, close_position);
        }
        return make_range(open_position,
                          Position{close_position.row_, close_position.column_ + 1});
    }

    // ---------- 引号 ----------
    char quote = '\0';
    bool quote_inner = false;
    switch (kind) {
    case TextObjectKind::InnerDoubleQuote:
        quote = '"';
        quote_inner = true;
        break;
    case TextObjectKind::AroundDoubleQuote:
        quote = '"';
        break;
    case TextObjectKind::InnerSingleQuote:
        quote = '\'';
        quote_inner = true;
        break;
    case TextObjectKind::AroundSingleQuote:
        quote = '\'';
        break;
    case TextObjectKind::InnerBacktick:
        quote = '`';
        quote_inner = true;
        break;
    case TextObjectKind::AroundBacktick:
        quote = '`';
        break;
    default:
        break;
    }
    if (quote != '\0') {
        const std::string& line = buffer_.GetLineAt(cursor.row_);
        std::vector<std::size_t> quotes;
        for (std::size_t index = 0; index < line.size(); ++index) {
            if (line[index] == quote) {
                quotes.push_back(index);
            }
        }
        std::size_t open_column = 0;
        std::size_t close_column = 0;
        bool found = false;
        for (std::size_t index = 0; index + 1 < quotes.size(); index += 2) {
            if (cursor.column_ >= quotes[index] && cursor.column_ <= quotes[index + 1]) {
                open_column = quotes[index];
                close_column = quotes[index + 1];
                found = true;
                break;
            }
        }
        if (!found) {
            return fail();
        }
        if (quote_inner) {
            return make_range(Position{cursor.row_, open_column + 1},
                              Position{cursor.row_, close_column});
        }
        //a"带一侧空白:优先后面的空白,没有则带前面的
        std::size_t around_begin = open_column;
        std::size_t around_end = close_column + 1;
        std::size_t next = around_end;
        while (next < line.size() && (line[next] == ' ' || line[next] == '\t')) {
            ++next;
        }
        if (next > around_end) {
            around_end = next;
        } else {
            std::size_t before = around_begin;
            while (before > 0 && (line[before - 1] == ' ' || line[before - 1] == '\t')) {
                --before;
            }
            around_begin = before;
        }
        return make_range(Position{cursor.row_, around_begin},
                          Position{cursor.row_, around_end});
    }

    return fail();
}

TextRange Editor::RangeForMotion(const EditorAction& action) {
    const Position from = window_.GetCursor();
    const std::size_t count = action.count_.value_or(1);
    yank_absolute_motion_ = false;

    if (!action.motion_.has_value()) {
        //dd/cc/yy/<</>>:从当前行开始count行
        TextRange range;
        range.begin_ = Position{from.row_, 0};
        const std::size_t end_row = std::min(from.row_ + (count == 0 ? 1 : count), buffer_.GetLineCount());
        range.end_ = Position{end_row, 0};
        range.linewise_ = true;
        return range;
    }

    Motion motion = *action.motion_;
    if (action.operation_.has_value() && *action.operation_ == OperatorKind::Yank &&
        motion == Motion::FileStart) {
        //ygg:光标跟gg的落点走(行首非空白),不保留原来的列
        yank_absolute_motion_ = true;
    }
    if (action.operation_.has_value() && *action.operation_ == OperatorKind::Change &&
        motion == Motion::WordForward) {
        //Vim的cw等价于ce:改到当前单词末尾,不吞掉后面的空格
        motion = Motion::WordEnd;
    }

    const std::string& line = buffer_.GetLineAt(from.row_);
    const std::size_t desired = BufferColumnToRenderColumn(line, from.column_);
    const Position target = ComputeMotionTarget(buffer_, from, motion, action.count_, desired);
    const MotionType type = TypeOfMotion(motion);

    //<,>碰到失败的竖直motion(最后一行按j/第一行按k)应当整条命令不做
    if ((motion == Motion::Up || motion == Motion::Down) && target.row_ == from.row_ &&
        action.operation_.has_value() &&
        (*action.operation_ == OperatorKind::ShiftLeft ||
         *action.operation_ == OperatorKind::ShiftRight)) {
        TextRange empty;
        empty.begin_ = from;
        empty.end_ = from;
        empty.linewise_ = true;
        return empty;
    }

    //{count}D/{count}C:下面行数不够时Vim整条命令失败
    if (motion == Motion::LineEnd && action.count_.has_value() &&
        *action.count_ > buffer_.GetLineCount() - from.row_) {
        TextRange empty;
        empty.begin_ = from;
        empty.end_ = from;
        empty.linewise_ = false;
        return empty;
    }

    //%在本行找不到括号时什么也不做,不能退化成“删除当前字符”
    if (motion == Motion::MatchBracket && target.row_ == from.row_ &&
        target.column_ == from.column_ && !action.count_.has_value()) {
        TextRange empty;
        empty.begin_ = from;
        empty.end_ = from;
        empty.linewise_ = false;
        return empty;
    }

    //{count}% 作为operator的motion是linewise;count越界则整条命令失败
    if (motion == Motion::MatchBracket && action.count_.has_value()) {
        if (*action.count_ < 1 || *action.count_ > 100) {
            TextRange empty;
            empty.begin_ = from;
            empty.end_ = from;
            empty.linewise_ = true;
            return empty;
        }
        TextRange range;
        const std::size_t first = std::min(from.row_, target.row_);
        const std::size_t last = std::max(from.row_, target.row_);
        range.begin_ = Position{first, 0};
        range.end_ = Position{last + 1, 0};
        range.linewise_ = true;
        return range;
    }

    if (type == MotionType::Linewise) {
        TextRange range;
        const std::size_t first = std::min(from.row_, target.row_);
        const std::size_t last = std::max(from.row_, target.row_);
        range.begin_ = Position{first, 0};
        range.end_ = Position{last + 1, 0};
        range.linewise_ = true;
        return range;
    }

    const bool backward =
        target.row_ < from.row_ || (target.row_ == from.row_ && target.column_ < from.column_);
    Position begin = backward ? target : from;
    Position end = backward ? from : target;
    if (type == MotionType::CharwiseInclusive) {
        ++end.column_;
    }

    //w/W在文件末尾会停在最后一个字符上;exclusive区间要把它包含进来,
    //否则dw只会删掉倒数第二个字符之前的内容
    if (type == MotionType::CharwiseExclusive &&
        (motion == Motion::WordForward || motion == Motion::BigWordForward) &&
        begin.row_ == end.row_ && end.row_ + 1 == buffer_.GetLineCount()) {
        const std::string& last_line = buffer_.GetLineAt(end.row_);
        if (!last_line.empty() && end.column_ + 1 == last_line.size()) {
            end.column_ = last_line.size();
        }
    }

    if (begin.row_ == end.row_ && begin.column_ >= end.column_) {
        //motion没有移动:d$、dw在文件末尾等情形仍要吃掉当前字符;dh/db这类向后motion则无事发生
        bool eat_current = false;
        switch (motion) {
        case Motion::Right:
        case Motion::LineEnd:
        case Motion::WordForward:
        case Motion::WordEnd:
        case Motion::BigWordForward:
        case Motion::BigWordEnd:
            eat_current = true;
            break;
        default:
            break;
        }
        if (eat_current) {
            const std::string& current_line = buffer_.GetLineAt(begin.row_);
            if (begin.column_ < current_line.size()) {
                end = Position{begin.row_, begin.column_ + 1};
            }
        }
    }

    TextRange range;
    range.begin_ = begin;
    range.end_ = end;
    range.linewise_ = false;
    return range;
}

TextRange Editor::RangeForVisual(std::size_t count) {
    Position anchor = visual_anchor_;
    Position cursor = window_.GetCursor();
    const bool backward =
        cursor.row_ < anchor.row_ || (cursor.row_ == anchor.row_ && cursor.column_ < anchor.column_);
    Position begin = backward ? cursor : anchor;
    Position end = backward ? anchor : cursor;

    if (count > 1) {
        const std::size_t last_row = buffer_.GetLineCount() - 1;
        end.row_ = std::min(end.row_ + count - 1, last_row);
        end.column_ = buffer_.GetLineAt(end.row_).size();
    } else {
        ++end.column_;
    }

    TextRange range;
    range.begin_ = begin;
    range.end_ = end;
    range.linewise_ = false;
    return range;
}

RegisterContent Editor::ExtractRange(const TextRange& range) const {
    RegisterContent content;
    if (range.linewise_) {
        const std::size_t first = range.begin_.row_;
        const std::size_t end = std::min(range.end_.row_, buffer_.GetLineCount());
        for (std::size_t row = first; row < end; ++row) {
            content.lines_.push_back(buffer_.GetLineAt(row));
        }
        content.linewise_ = true;
        return content;
    }

    const std::string text = buffer_.GetCharwiseText(range);
    content.linewise_ = false;
    if (text.empty()) {
        return content;
    }
    std::string current;
    for (char value : text) {
        if (value == '\n') {
            content.lines_.push_back(current);
            current.clear();
        } else {
            current.push_back(value);
        }
    }
    content.lines_.push_back(current);
    return content;
}

void Editor::ApplyOperatorToRange(OperatorKind operation, const TextRange& range,
                                  std::optional<char> reg) {
    if (range.linewise_) {
        if (range.end_.row_ <= range.begin_.row_) {
            return;
        }
    } else if (range.begin_.row_ == range.end_.row_ && range.begin_.column_ >= range.end_.column_) {
        return;
    }

    BeginChange();
    pending_undo_cursor_ = range.begin_;

    if (operation == OperatorKind::Yank) {
        registers_.Set(reg, ExtractRange(range));
        if (range.linewise_) {
            //整行yank:向前时光标不动,向后时移动到区间首行;
            //ygg这种绝对motion要按motion落点(行首非空白),其余保留原列
            std::size_t column = window_.GetCursor().column_;
            if (yank_absolute_motion_) {
                column = FirstNonBlankColumn(buffer_.GetLineAt(range.begin_.row_));
            }
            PlaceCursor(Position{range.begin_.row_, column});
            yank_absolute_motion_ = false;
        } else {
            PlaceCursor(range.begin_);
        }
        EndChange();
        return;
    }

    if (operation == OperatorKind::ShiftLeft || operation == OperatorKind::ShiftRight) {
        ShiftLines(range, operation == OperatorKind::ShiftRight);
        EndChange();
        return;
    }

    registers_.Set(reg, ExtractRange(range));

    if (operation == OperatorKind::Delete) {
        buffer_.DeleteText(range);
        Position target = range.begin_;
        if (range.linewise_) {
            if (target.row_ >= buffer_.GetLineCount()) {
                target.row_ = buffer_.GetLineCount() - 1;
            }
            target.column_ = FirstNonBlankColumn(buffer_.GetLineAt(target.row_));
        }
        PlaceCursor(target);
        EndChange();
        return;
    }

    //Change:删除后进入插入模式,撤销节点等Esc时再提交
    if (range.linewise_) {
        const std::size_t row = range.begin_.row_;
        buffer_.SetLineText(row, "");
        if (range.end_.row_ > row + 1) {
            buffer_.DeleteLineRange(row + 1, range.end_.row_ - row - 1);
        }
        mode_ = Mode::Insert;
        message_.clear();
        insert_keys_.clear();
        insert_kind_ = ActionKind::InsertBefore;
        insert_count_ = 1;
        insert_change_base_ = buffer_.GetChangeCount();
        window_.SetCursor(buffer_, Position{row, 0}, true);
        return;
    }

    buffer_.DeleteText(range);
    Position start = range.begin_;
    if (start.row_ >= buffer_.GetLineCount()) {
        start.row_ = buffer_.GetLineCount() - 1;
    }
    //删除后光标可能落在行尾之后,插入模式允许停在行末
    start.column_ = std::min(start.column_, buffer_.GetLineAt(start.row_).size());
    mode_ = Mode::Insert;
    message_.clear();
    insert_keys_.clear();
    insert_kind_ = ActionKind::InsertBefore;
    insert_count_ = 1;
    insert_change_base_ = buffer_.GetChangeCount();
    window_.SetCursor(buffer_, start, true);
}

void Editor::PlaceCursor(Position position) { window_.SetCursor(buffer_, position, false); }



void Editor::DeleteCharacters(std::size_t count, bool before, std::optional<char> reg) {
    const Position cursor = window_.GetCursor();
    const std::string& line = buffer_.GetLineAt(cursor.row_);
    if (line.empty()) {
        return;
    }
    if (count == 0) {
        count = 1;
    }

    Position begin;
    Position end;
    if (before) {
        if (cursor.column_ == 0) {
            return;
        }
        const std::size_t length = std::min(count, cursor.column_);
        begin = Position{cursor.row_, cursor.column_ - length};
        end = Position{cursor.row_, cursor.column_};
    } else {
        if (cursor.column_ >= line.size()) {
            return;
        }
        const std::size_t length = std::min(count, line.size() - cursor.column_);
        begin = cursor;
        end = Position{cursor.row_, cursor.column_ + length};
    }

    TextRange range;
    range.begin_ = begin;
    range.end_ = end;
    range.linewise_ = false;
    ApplyOperatorToRange(OperatorKind::Delete, range, reg);
}

void Editor::ReplaceCharacters(char value, std::size_t count) {
    const Position cursor = window_.GetCursor();
    const std::string& line = buffer_.GetLineAt(cursor.row_);
    if (count == 0) {
        count = 1;
    }
    if (value == '\n') {
        //r<CR>:回车不是合法参数,整条命令失败,什么都不改
        return;
    }
    if (cursor.column_ + count > line.size()) {
        //字符不够时Vim整条命令失败,什么都不改
        return;
    }

    BeginChange();
    pending_undo_cursor_ = cursor;

    for (std::size_t i = 0; i < count; ++i) {
        buffer_.SetCharacter(cursor.row_, cursor.column_ + i, value);
    }
    PlaceCursor(Position{cursor.row_, cursor.column_ + count - 1});
    EndChange();
}

void Editor::Paste(std::size_t count, bool after, std::optional<char> reg) {
    const RegisterContent content = registers_.Get(reg);
    if (content.Empty()) {
        return;
    }
    if (count == 0) {
        count = 1;
    }

    BeginChange();
    const Position cursor = window_.GetCursor();

    if (content.linewise_) {
        const std::size_t start = after ? cursor.row_ + 1 : cursor.row_;
        std::size_t row = start;
        for (std::size_t i = 0; i < count; ++i) {
            for (const std::string& line : content.lines_) {
                buffer_.InsertLine(row, line);
                ++row;
            }
        }
        ShiftMarksForInsertedLines(start, row - start);
        pending_undo_cursor_ = Position{start, 0};
        const std::size_t target_row = std::min(start, buffer_.GetLineCount() - 1);
        PlaceCursor(Position{target_row, FirstNonBlankColumn(buffer_.GetLineAt(target_row))});
        EndChange();
        return;
    }

    const std::string& line = buffer_.GetLineAt(cursor.row_);
    Position at = cursor;
    if (after) {
        at.column_ = std::min(cursor.column_ + 1, line.size());
    }
    pending_undo_cursor_ = at;

    std::string text;
    for (std::size_t i = 0; i < content.lines_.size(); ++i) {
        if (i > 0) {
            text += '\n';
        }
        text += content.lines_[i];
    }

    std::string repeated;
    for (std::size_t i = 0; i < count; ++i) {
        repeated += text;
    }

    buffer_.InsertTextAt(at, repeated);

    Position last = at;
    if (!repeated.empty()) {
        last = AdvancePosition(at, repeated.substr(0, repeated.size() - 1));
    }
    PlaceCursor(last);
    EndChange();
}

void Editor::JoinLines(std::size_t count) {
    if (count < 2) {
        count = 2;
    }
    BeginChange();
    pending_undo_cursor_ = window_.GetCursor();
    const std::size_t row = window_.GetCursor().row_;
    Position join_position = window_.GetCursor();

    for (std::size_t i = 1; i < count; ++i) {
        if (row + 1 >= buffer_.GetLineCount()) {
            break;
        }
        std::string current = buffer_.GetLineAt(row);
        std::string next = buffer_.GetLineAt(row + 1);
        std::size_t first = 0;
        while (first < next.size() && IsBlankCharacter(next[first])) {
            ++first;
        }
        next = next.substr(first);

        std::string joined = current;
        if (!next.empty()) {
            if (current.empty() || next[0] == ')') {
                joined += next;
            } else if (IsBlankCharacter(current.back())) {
                //当前行结尾已经有空白,Vim直接沿用,不再额外补空格
                joined += next;
            } else {
                joined += ' ';
                joined += next;
            }
        }
        buffer_.SetLineText(row, joined);
        buffer_.DeleteLineRange(row + 1, 1);
        join_position = Position{row, current.size()};
    }

    PlaceCursor(join_position);
    EndChange();
}

void Editor::ToggleCaseNormal(std::size_t count) {
    const Position cursor = window_.GetCursor();
    std::string line = buffer_.GetLineAt(cursor.row_);
    if (line.empty()) {
        return;
    }
    if (count == 0) {
        count = 1;
    }
    const std::size_t length = std::min(count, line.size() - cursor.column_);

    BeginChange();
    pending_undo_cursor_ = cursor;
    for (std::size_t i = 0; i < length; ++i) {
        char& value = line[cursor.column_ + i];
        if (std::islower(static_cast<unsigned char>(value)) != 0) {
            value = static_cast<char>(std::toupper(static_cast<unsigned char>(value)));
        } else {
            value = static_cast<char>(std::tolower(static_cast<unsigned char>(value)));
        }
    }
    buffer_.SetLineText(cursor.row_, line);
    const std::size_t new_column = std::min(cursor.column_ + length, line.size() - 1);
    PlaceCursor(Position{cursor.row_, new_column});
    EndChange();
}

void Editor::ToggleCaseRange(const TextRange& range) {
    BeginChange();
    pending_undo_cursor_ = range.begin_;
    const std::size_t first_row = range.begin_.row_;
    const std::size_t last_row = std::min(range.end_.row_, buffer_.GetLineCount() - 1);

    for (std::size_t row = first_row; row <= last_row; ++row) {
        std::string line = buffer_.GetLineAt(row);
        std::size_t from = 0;
        std::size_t to = line.size();
        if (!range.linewise_) {
            if (row == range.begin_.row_) {
                from = std::min(range.begin_.column_, line.size());
            }
            if (row == range.end_.row_) {
                to = std::min(range.end_.column_, line.size());
            }
        }
        if (from >= to) {
            continue;
        }
        for (std::size_t column = from; column < to; ++column) {
            char& value = line[column];
            if (std::islower(static_cast<unsigned char>(value)) != 0) {
                value = static_cast<char>(std::toupper(static_cast<unsigned char>(value)));
            } else {
                value = static_cast<char>(std::tolower(static_cast<unsigned char>(value)));
            }
        }
        buffer_.SetLineText(row, line);
    }
    PlaceCursor(range.begin_);
    EndChange();
}

void Editor::ShiftLines(const TextRange& range, bool right) {
    const std::size_t first_row = range.begin_.row_;
    std::size_t last_row = range.linewise_
                               ? (range.end_.row_ > 0 ? range.end_.row_ - 1 : 0)
                               : range.end_.row_;
    last_row = std::min(last_row, buffer_.GetLineCount() - 1);

    BeginChange();
    pending_undo_cursor_ = Position{first_row, 0};
    for (std::size_t row = first_row; row <= last_row; ++row) {
        std::string line = buffer_.GetLineAt(row);
        if (line.empty()) {
            continue;
        }
        if (right) {
            line = std::string(shiftWidth, ' ') + line;
        } else {
            std::size_t remove = 0;
            if (line[0] == '\t') {
                remove = 1;
            } else {
                while (remove < line.size() && remove < shiftWidth && line[remove] == ' ') {
                    ++remove;
                }
            }
            line.erase(0, remove);
        }
        buffer_.SetLineText(row, line);
    }
    PlaceCursor(Position{first_row, FirstNonBlankColumn(buffer_.GetLineAt(first_row))});
    EndChange();
}



Editor::Snapshot Editor::Capture() const {
    Snapshot snapshot;
    snapshot.lines_ = buffer_.GetLines();
    snapshot.modified_ = buffer_.IsModified();
    snapshot.cursor_ = window_.GetCursor();
    return snapshot;
}

void Editor::Restore(const Snapshot& snapshot) {
    buffer_.RestoreLines(snapshot.lines_, snapshot.modified_);
    window_.SetCursor(buffer_, snapshot.cursor_, false);
}

void Editor::BeginChange() {
    if (pending_snapshot_.has_value()) {
        return;
    }
    pending_snapshot_ = Capture();
    pending_change_base_ = buffer_.GetChangeCount();
    pending_undo_cursor_ = window_.GetCursor();
}

void Editor::EndChange() {
    if (suspend_change_depth_ > 0) {
        return;
    }
    if (!pending_snapshot_.has_value()) {
        return;
    }
    Snapshot snapshot = *pending_snapshot_;
    pending_snapshot_.reset();
    if (buffer_.GetChangeCount() == pending_change_base_) {
        return; //命令没有真正改动内容,i<Esc>不产生撤销节点
    }
    snapshot.cursor_ = pending_undo_cursor_;

    const std::size_t row = buffer_.GetLastChangedRow();
    if (row < snapshot.lines_.size()) {
        if (!line_undo_.valid_ || line_undo_.row_ != row) {
            line_undo_.row_ = row;
            line_undo_.line_count_ = buffer_.GetLineCount();
            line_undo_.text_ = snapshot.lines_[row];
            line_undo_.valid_ = true;
        }
    }

    undo_stack_.push_back(std::move(snapshot));
    redo_stack_.clear();
}

void Editor::Undo(std::size_t count) {
    if (count == 0) {
        count = 1;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (undo_stack_.empty()) {
            break;
        }
        Snapshot snapshot = undo_stack_.back();
        undo_stack_.pop_back();

        //Vim撤销/重做都把光标放回修改起点,redo状态也用同一个光标
        Snapshot current = Capture();
        current.cursor_ = snapshot.cursor_;
        redo_stack_.push_back(std::move(current));

        Restore(snapshot);
        line_undo_.valid_ = false;
    }
}

void Editor::Redo(std::size_t count) {
    if (count == 0) {
        count = 1;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (redo_stack_.empty()) {
            break;
        }
        Snapshot snapshot = redo_stack_.back();
        redo_stack_.pop_back();

        Snapshot current = Capture();
        current.cursor_ = snapshot.cursor_;
        undo_stack_.push_back(std::move(current));

        Restore(snapshot);
        line_undo_.valid_ = false;
    }
}

void Editor::UndoLineChange() {
    if (!line_undo_.valid_ || line_undo_.row_ >= buffer_.GetLineCount()) {
        return;
    }
    //行数变过(比如dd/o)时,同一个行号已经不是原来那行了,此时不做整行恢复,避免改坏别的行
    if (buffer_.GetLineCount() != line_undo_.line_count_) {
        return;
    }
    BeginChange();
    std::string current = buffer_.GetLineAt(line_undo_.row_);
    buffer_.SetLineText(line_undo_.row_, line_undo_.text_);
    line_undo_.text_ = std::move(current);
    line_undo_.valid_ = true;
    const std::string& line = buffer_.GetLineAt(line_undo_.row_);
    PlaceCursor(Position{line_undo_.row_, FirstNonBlankColumn(line)});
    EndChange();
}

std::string Editor::RecordedKeysToText() const {
    std::string text;
    for (const KeyEvent& key : recorded_keys_) {
        if (key.code_ == KeyCode::Character) {
            text.push_back(key.value_);
        } else if (key.code_ == KeyCode::Enter) {
            text.push_back('\n');
        } else if (key.code_ == KeyCode::Backspace) {
            text.push_back('\b');
        } else if (key.code_ == KeyCode::Escape) {
            text.push_back('\x1b');
        }
    }
    return text;
}

std::vector<KeyEvent> Editor::TextToKeys(const std::string& text) const {
    std::vector<KeyEvent> keys;
    for (char value : text) {
        if (value == '\n') {
            keys.push_back(KeyEvent{KeyCode::Enter, 0});
        } else if (value == '\b') {
            keys.push_back(KeyEvent{KeyCode::Backspace, 0});
        } else if (value == '\x1b') {
            keys.push_back(KeyEvent{KeyCode::Escape, 0});
        } else {
            keys.push_back(KeyEvent::Character(value));
        }
    }
    return keys;
}

void Editor::StartMacro(char name) {
    recording_ = true;
    recording_register_ = name;
    recorded_keys_.clear();
}

void Editor::StopMacro() {
    if (!recording_) {
        return;
    }
    recording_ = false;

    RegisterContent content;
    content.linewise_ = false;
    const std::string text = RecordedKeysToText();
    std::string current;
    for (char value : text) {
        if (value == '\n') {
            content.lines_.push_back(current);
            current.clear();
        } else {
            current.push_back(value);
        }
    }
    content.lines_.push_back(current);
    registers_.SetNamed(recording_register_, content);

    last_recorded_register_ = recording_register_;
    recorded_keys_.clear();
    command_keys_.clear();
}

void Editor::PlayMacro(char name, std::size_t count) {
    if (name == '@') {
        if (last_played_register_ == 0) {
            return;
        }
        name = last_played_register_;
    }
    if (name < 'a' || name > 'z') {
        return;
    }

    RegisterContent content;
    if (!registers_.TryGetNamed(name, content)) {
        return; //未设置的寄存器什么都不做
    }
    std::string text;
    for (std::size_t i = 0; i < content.lines_.size(); ++i) {
        if (i > 0) {
            text.push_back('\n');
        }
        text += content.lines_[i];
    }
    const std::vector<KeyEvent> keys = TextToKeys(text);
    last_played_register_ = name;
    if (keys.empty()) {
        return;
    }

    if (count == 0) {
        count = 1;
    }
    BeginChange();
    ++suspend_change_depth_;
    for (std::size_t i = 0; i < count; ++i) {
        ReplayKeys(keys);
    }
    --suspend_change_depth_;
    EndChange();
}

void Editor::ShiftMarksForInsertedLines(std::size_t row, std::size_t count) {    if (count == 0) {
        return;
    }
    for (auto& entry : marks_) {
        if (entry.second.row_ >= row) {
            entry.second.row_ += count;
        }
    }
}

void Editor::AdjustMarksForSplit(std::size_t row, std::size_t column) {
    for (auto& entry : marks_) {
        Position& mark = entry.second;
        if (mark.row_ > row) {
            ++mark.row_;
        } else if (mark.row_ == row && mark.column_ > column) {
            //正好落在拆分点上的mark留在左半边(Vim行为)
            ++mark.row_;
            mark.column_ -= column;
        }
    }
}

void Editor::AdjustMarksForJoin(std::size_t row, std::size_t joined_length) {
    for (auto& entry : marks_) {
        Position& mark = entry.second;
        if (mark.row_ == row + 1) {
            mark.row_ = row;
            mark.column_ += joined_length;
        } else if (mark.row_ > row + 1) {
            --mark.row_;
        }
    }
}

std::vector<KeyEvent> Editor::BuildReplayKeys(std::optional<std::size_t> count) const {
    if (!count.has_value() || last_change_keys_.empty()) {
        return last_change_keys_;
    }
    std::vector<KeyEvent> keys = last_change_keys_;
    std::size_t prefix = 0;
    if (keys.size() >= 2 && keys[0].IsCharacter('"')) {
        prefix = 2; //寄存器前缀不属于计数
    }
    std::size_t index = prefix;
    while (index < keys.size() && keys[index].code_ == KeyCode::Character &&
           keys[index].value_ >= '0' && keys[index].value_ <= '9') {
        ++index;
    }

    std::vector<KeyEvent> result;
    result.insert(result.end(), keys.begin(), keys.begin() + static_cast<std::ptrdiff_t>(prefix));
    const std::string digits = std::to_string(*count);
    for (char digit : digits) {
        result.push_back(KeyEvent::Character(digit));
    }
    result.insert(result.end(), keys.begin() + static_cast<std::ptrdiff_t>(index), keys.end());
    return result;
}

void Editor::RepeatLastChange(std::optional<std::size_t> count) {
    if (last_change_keys_.empty()) {
        return;
    }
    const std::vector<KeyEvent> keys = BuildReplayKeys(count);
    const std::vector<std::string> before = buffer_.GetLines();

    normal_parser_.Reset();
    command_keys_.clear();

    BeginChange();
    ++suspend_change_depth_;
    ReplayKeys(keys);
    --suspend_change_depth_;
    EndChange();

    normal_parser_.Reset();
    command_keys_.clear();

    //成功重复时,新的计数成为下一次.的默认
    if (buffer_.GetLines() != before) {
        last_change_keys_ = keys;
    }
}

void Editor::FinishCommand() {
    if (replay_depth_ == 0) {
        const bool changed = buffer_.GetLines() != command_start_lines_;
        if (!repeat_running_ && !suppress_record_ && changed) {
            last_change_keys_ = command_keys_;
        }
        repeat_running_ = false;
        suppress_record_ = false;
    }
    command_keys_.clear();
    EndChange();
}

void Editor::ReplayKeys(const std::vector<KeyEvent>& keys) {
    ++replay_depth_;
    for (const KeyEvent& key : keys) {
        ProcessKey(key);
    }
    --replay_depth_;
}

} // namespace sjtu
