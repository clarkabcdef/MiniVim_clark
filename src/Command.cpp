#include "Command.hpp"

namespace sjtu {
namespace {

//把普通按键翻译成对应的motion;不是motion键就返回nullopt
std::optional<Motion> MotionForKey(char value) {
    switch (value) {
    case 'h':
        return Motion::Left;
    case 'j':
        return Motion::Down;
    case 'k':
        return Motion::Up;
    case 'l':
        return Motion::Right;
    case '0':
        return Motion::LineStart;
    case '$':
        return Motion::LineEnd;
    case '^':
        return Motion::FirstNonBlank;
    case 'G':
        return Motion::FileEnd;
    case 'w':
        return Motion::WordForward;
    case 'e':
        return Motion::WordEnd;
    case 'b':
        return Motion::WordBackward;
    case 'W':
        return Motion::BigWordForward;
    case 'E':
        return Motion::BigWordEnd;
    case 'B':
        return Motion::BigWordBackward;
    case '%':
        return Motion::MatchBracket;
    default:
        return std::nullopt;
    }
}

//操作符键;同一个键连按两次表示整行(dd/cc/yy/<</>>)
std::optional<OperatorKind> OperatorForKey(char value) {
    switch (value) {
    case 'd':
        return OperatorKind::Delete;
    case 'c':
        return OperatorKind::Change;
    case 'y':
        return OperatorKind::Yank;
    case '<':
        return OperatorKind::ShiftLeft;
    case '>':
        return OperatorKind::ShiftRight;
    default:
        return std::nullopt;
    }
}

bool IsMarkCharacter(char value) {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
}

std::optional<TextObjectKind> TextObjectForKey(char value, bool inner) {
    switch (value) {
    case 'w':
        return inner ? TextObjectKind::InnerWord : TextObjectKind::AroundWord;
    case 'W':
        return inner ? TextObjectKind::InnerBigWord : TextObjectKind::AroundBigWord;
    case '(':
    case ')':
    case 'b':
        return inner ? TextObjectKind::InnerParen : TextObjectKind::AroundParen;
    case '[':
    case ']':
        return inner ? TextObjectKind::InnerBracket : TextObjectKind::AroundBracket;
    case '{':
    case '}':
    case 'B':
        return inner ? TextObjectKind::InnerBrace : TextObjectKind::AroundBrace;
    case '<':
    case '>':
        return inner ? TextObjectKind::InnerAngle : TextObjectKind::AroundAngle;
    case '"':
        return inner ? TextObjectKind::InnerDoubleQuote : TextObjectKind::AroundDoubleQuote;
    case '\'':
        return inner ? TextObjectKind::InnerSingleQuote : TextObjectKind::AroundSingleQuote;
    case '`':
        return inner ? TextObjectKind::InnerBacktick : TextObjectKind::AroundBacktick;
    default:
        return std::nullopt;
    }
}

} // namespace

EditorAction NormalModeParser::Feed(KeyEvent key) {
    if (key.code_ == KeyCode::Escape) {
        Reset();
        EditorAction action;
        action.kind_ = ActionKind::Escape;
        return action;
    }

    // Ctrl-r 也是Character(0x12),必须在普通字符分支之前拦下来
    if (key.IsControl('r')) {
        pending_operator_.reset();
        operator_count_ = 0;
        prefix_ = Prefix::None;
        EditorAction action;
        action.kind_ = ActionKind::Redo;
        action.count_ = TakeCount();
        action.register_ = TakeRegister();
        return action;
    }

    //Ctrl-e/y/d/u 也是Character,必须在普通字符分支之前拦下来
    if (key.IsControl('e') || key.IsControl('y') || key.IsControl('d') || key.IsControl('u')) {
        EditorAction action;
        if (key.IsControl('e')) {
            action.kind_ = ActionKind::ScrollDownLine;
        } else if (key.IsControl('y')) {
            action.kind_ = ActionKind::ScrollUpLine;
        } else if (key.IsControl('d')) {
            action.kind_ = ActionKind::ScrollHalfDown;
        } else {
            action.kind_ = ActionKind::ScrollHalfUp;
        }
        action.count_ = TakeCount();
        action.register_ = TakeRegister();
        return action;
    }

    // 1. 先处理各种“前缀等待下一个字符”的状态
    if (prefix_ == Prefix::Register) {
        prefix_ = Prefix::None;
        if (key.code_ == KeyCode::Character) {
            pending_register_ = key.value_;
        } else {
            ClearTransient();
        }
        return {};
    }
    if (prefix_ == Prefix::Mark || prefix_ == Prefix::GotoMark) {
        const bool set_mark = prefix_ == Prefix::Mark;
        prefix_ = Prefix::None;
        if (key.code_ == KeyCode::Character && IsMarkCharacter(key.value_)) {
            EditorAction action;
            action.kind_ = set_mark ? ActionKind::SetMark : ActionKind::GotoMark;
            action.character_ = key.value_;
            action.count_ = TakeCount();
            action.register_ = TakeRegister();
            return action;
        }
        ClearTransient();
        return {};
    }
    if (prefix_ == Prefix::Replace) {
        prefix_ = Prefix::None;
        if (key.code_ == KeyCode::Character || key.code_ == KeyCode::Enter) {
            EditorAction action;
            action.kind_ = ActionKind::ReplaceCharacter;
            action.character_ = key.code_ == KeyCode::Enter ? '\n' : key.value_;
            action.count_ = TakeCount();
            action.register_ = TakeRegister();
            return action;
        }
        ClearTransient();
        return {};
    }
    if (prefix_ == Prefix::TextObject) {
        prefix_ = Prefix::None;
        if (key.code_ == KeyCode::Character && pending_operator_.has_value()) {
            if (const auto kind = TextObjectForKey(key.value_, textobject_inner_)) {
                const EditorAction action = WithOperation(*pending_operator_, std::nullopt);
                EditorAction result = action;
                result.textobject_ = kind;
                return result;
            }
        }
        ClearTransient();
        return {};
    }
    if (prefix_ == Prefix::G) {
        prefix_ = Prefix::None;
        if (key.code_ == KeyCode::Character) {
            switch (key.value_) {
            case 'g':
                return WithMotion(Motion::FileStart);
            case 'e':
                return WithMotion(Motion::WordEndBackward);
            case 'E':
                return WithMotion(Motion::BigWordEndBackward);
            default:
                break;
            }
        }
        ClearTransient();
        return {};
    }
    if (prefix_ == Prefix::Z) {
        prefix_ = Prefix::None;
        if (key.code_ == KeyCode::Character) {
            EditorAction action;
            if (key.value_ == 't') {
                action.kind_ = ActionKind::ScrollTop;
            } else if (key.value_ == 'z') {
                action.kind_ = ActionKind::ScrollCenter;
            } else if (key.value_ == 'b') {
                action.kind_ = ActionKind::ScrollBottom;
            } else {
                ClearTransient();
                return {};
            }
            action.count_ = TakeCount();
            action.register_ = TakeRegister();
            return action;
        }
        ClearTransient();
        return {};
    }

    // 2. 普通字符键
    if (key.code_ == KeyCode::Character) {
        const char value = key.value_;

        // 数字计数:0只有在已经输入数字时才是计数的一部分
        if (value >= '1' && value <= '9') {
            count_ = count_ * 10 + static_cast<std::size_t>(value - '0');
            return {};
        }
        if (value == '0' && count_ > 0) {
            count_ *= 10;
            return {};
        }
        if (value == '"') {
            prefix_ = Prefix::Register;
            return {};
        }

        // 3. 可视模式:操作符直接作用于选区,不需要再等motion
        if (visual_) {
            switch (value) {
            case 'v': {
                visual_ = false;
                EditorAction action;
                action.kind_ = ActionKind::ExitVisual;
                return action;
            }
            case 'd':
            case 'c':
            case 'y':
            case 'x': {
                EditorAction action;
                action.kind_ = ActionKind::Operator;
                action.operation_ = (value == 'c') ? OperatorKind::Change
                                    : (value == 'y') ? OperatorKind::Yank
                                                     : OperatorKind::Delete;
                action.count_ = TakeCount();
                action.register_ = TakeRegister();
                return action;
            }
            case '<':
            case '>': {
                EditorAction action;
                action.kind_ = ActionKind::Operator;
                action.operation_ = value == '<' ? OperatorKind::ShiftLeft : OperatorKind::ShiftRight;
                action.count_ = TakeCount();
                action.register_ = TakeRegister();
                return action;
            }
            case '~': {
                EditorAction action;
                action.kind_ = ActionKind::ToggleCase;
                action.count_ = TakeCount();
                action.register_ = TakeRegister();
                return action;
            }
            default:
                break;
            }
        }

        // 4. 已经按了操作符:下一个键要么是motion,要么是同一个操作符(整行)
        if (pending_operator_.has_value()) {
            if (value == 'g') {
                prefix_ = Prefix::G;
                return {};
            }
            if (value == 'i' || value == 'a') {
                textobject_inner_ = value == 'i';
                prefix_ = Prefix::TextObject;
                return {};
            }
            if (const auto motion = MotionForKey(value)) {
                return WithOperation(*pending_operator_, motion);
            }
            if (const auto operation = OperatorForKey(value);
                operation.has_value() && *operation == *pending_operator_) {
                return WithOperation(*operation, std::nullopt);
            }
            ClearTransient();
            return {};
        }

        // 5. 操作符键本身:进入等待motion的状态
        if (const auto operation = OperatorForKey(value)) {
            operator_count_ = count_; //“2d3w”里的2先存起来,和后面的3相乘
            count_ = 0;
            pending_operator_ = operation;
            return {};
        }

        // 6. 普通motion
        if (const auto motion = MotionForKey(value)) {
            return WithMotion(*motion);
        }

        // 7. 其余单键命令
        EditorAction action;
        switch (value) {
        case 'i':
            action.kind_ = ActionKind::InsertBefore;
            break;
        case 'I':
            action.kind_ = ActionKind::InsertAtLineStart;
            break;
        case 'a':
            action.kind_ = ActionKind::InsertAfter;
            break;
        case 'A':
            action.kind_ = ActionKind::InsertAtLineEnd;
            break;
        case 'o':
            action.kind_ = ActionKind::InsertLineBelow;
            break;
        case 'O':
            action.kind_ = ActionKind::InsertLineAbove;
            break;
        case 'x':
            action.kind_ = ActionKind::DeleteChar;
            break;
        case 'X':
            action.kind_ = ActionKind::DeleteCharBefore;
            break;
        case 'D':
            return WithOperation(OperatorKind::Delete, Motion::LineEnd);
        case 'C':
            return WithOperation(OperatorKind::Change, Motion::LineEnd);
        case 'Y':
            return WithOperation(OperatorKind::Yank, std::nullopt);
        case 'p':
            action.kind_ = ActionKind::PasteAfter;
            break;
        case 'P':
            action.kind_ = ActionKind::PasteBefore;
            break;
        case 'J':
            action.kind_ = ActionKind::JoinLines;
            break;
        case '~':
            action.kind_ = ActionKind::ToggleCase;
            break;
        case 'u':
            action.kind_ = ActionKind::Undo;
            break;
        case 'U':
            action.kind_ = ActionKind::UndoLine;
            break;
        case '.':
            action.kind_ = ActionKind::RepeatLastChange;
            break;
        case 'v':
            visual_ = true;
            action.kind_ = ActionKind::EnterVisual;
            break;
        case ':':
            action.kind_ = ActionKind::EnterCommandLine;
            break;
        case '/':
        case '?':
            action.kind_ = ActionKind::EnterSearch;
            action.character_ = value;
            break;
        case 'n':
            action.kind_ = ActionKind::NextSearch;
            break;
        case 'N':
            action.kind_ = ActionKind::PreviousSearch;
            break;
        case 'r':
            prefix_ = Prefix::Replace;
            return {};
        case 'm':
            prefix_ = Prefix::Mark;
            return {};
        case '`':
            prefix_ = Prefix::GotoMark;
            return {};
        case 'g':
            prefix_ = Prefix::G;
            return {};
        case 'z':
            prefix_ = Prefix::Z;
            return {};
        default:
            ClearTransient();
            return {};
        }
        action.count_ = TakeCount();
        action.register_ = TakeRegister();
        return action;
    }

    // 8. 特殊按键
    switch (key.code_) {
    case KeyCode::ArrowLeft:
        return WithMotion(Motion::Left);
    case KeyCode::ArrowRight:
        return WithMotion(Motion::Right);
    case KeyCode::ArrowUp:
        return WithMotion(Motion::Up);
    case KeyCode::ArrowDown:
        return WithMotion(Motion::Down);
    case KeyCode::Enter:
        return WithMotion(Motion::NextLineFirstNonBlank);
    case KeyCode::Delete: {
        EditorAction action;
        action.kind_ = ActionKind::DeleteChar;
        action.count_ = TakeCount();
        action.register_ = TakeRegister();
        return action;
    }
    default:
        return {};
    }
}

EditorAction NormalModeParser::WithMotion(Motion motion) {
    if (pending_operator_.has_value()) {
        return WithOperation(*pending_operator_, motion);
    }
    EditorAction action;
    action.kind_ = ActionKind::Move;
    action.motion_ = motion;
    action.count_ = TakeCount();
    action.register_ = TakeRegister();
    return action;
}

EditorAction NormalModeParser::WithOperation(OperatorKind operation, std::optional<Motion> motion) {
    pending_operator_.reset();
    EditorAction action;
    action.kind_ = ActionKind::Operator;
    action.operation_ = operation;
    action.motion_ = motion;

    //操作符前后的计数相乘:2d3w == d6w
    const std::optional<std::size_t> after = TakeCount();
    if (operator_count_ > 0 || after.has_value()) {
        const std::size_t before = operator_count_ > 0 ? operator_count_ : 1;
        action.count_ = before * after.value_or(1);
    }
    operator_count_ = 0;
    action.register_ = TakeRegister();
    return action;
}

std::optional<std::size_t> NormalModeParser::TakeCount() {
    if (count_ == 0) {
        return std::nullopt;
    }
    const std::size_t value = count_;
    count_ = 0;
    return value;
}

std::optional<char> NormalModeParser::TakeRegister() {
    const std::optional<char> value = pending_register_;
    pending_register_.reset();
    return value;
}

void NormalModeParser::ClearTransient() {
    count_ = 0;
    operator_count_ = 0;
    prefix_ = Prefix::None;
    pending_register_.reset();
    pending_operator_.reset();
}

void NormalModeParser::Reset() { ClearTransient(); }

bool NormalModeParser::HasPending() const noexcept {
    return count_ > 0 || prefix_ != Prefix::None || pending_register_.has_value() ||
           pending_operator_.has_value();
}

void NormalModeParser::SetVisualMode(bool visual) noexcept { visual_ = visual; }

} // namespace sjtu
