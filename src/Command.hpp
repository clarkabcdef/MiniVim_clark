/*
Command.hpp
用来将NormalMode下的用户输入转化成Editor可以看懂的EditorAction
Advanced里命令不再是“一个按键一个Action”:数字计数、操作符、g/z前缀、寄存器、
marks都需要跨按键保存状态,所以NormalModeParser变成了一个小型状态机.
*/
#ifndef MINIVIM_COMMAND_HPP
#define MINIVIM_COMMAND_HPP

#include <cstddef>
#include <optional>

#include "Key.hpp"
#include "Types.hpp"


namespace sjtu {

//ActionKind是给NormalMode的用户命令的简单枚举类
enum class ActionKind {
    None,
    Move,
    Operator,          // 操作符 + motion,或整行操作符(dd/cc/yy/<</>>)
    InsertBefore,      // i
    InsertAfter,       // a
    InsertAtLineStart, // I
    InsertAtLineEnd,   // A
    InsertLineBelow,   // o
    InsertLineAbove,   // O
    EnterCommandLine,  // :
    EnterSearch,       // / 或 ?
    NextSearch,        // n
    PreviousSearch,    // N
    ScrollTop,         // zt
    ScrollCenter,      // zz
    ScrollBottom,      // zb
    ScrollDownLine,    // C-e
    ScrollUpLine,      // C-y
    ScrollHalfDown,    // C-d
    ScrollHalfUp,      // C-u
    EnterVisual,       // v
    ExitVisual,
    DeleteChar,        // x / Del
    DeleteCharBefore,  // X
    ReplaceCharacter,  // r
    PasteAfter,        // p
    PasteBefore,       // P
    JoinLines,         // J
    ToggleCase,        // ~
    Undo,              // u
    Redo,              // C-r
    UndoLine,          // U
    RepeatLastChange,  // .
    SetMark,           // m
    GotoMark,          // `
    Escape,            // 取消当前未完成的命令
};

//d/c/y/</> 五种操作符
enum class OperatorKind {
    Delete,
    Change,
    Yank,
    ShiftLeft,
    ShiftRight,
};

//文本对象:inner/around + word/WORD/括号/引号
enum class TextObjectKind {
    InnerWord,
    AroundWord,
    InnerBigWord,
    AroundBigWord,
    InnerParen,
    AroundParen,
    InnerBracket,
    AroundBracket,
    InnerBrace,
    AroundBrace,
    InnerAngle,
    AroundAngle,
    InnerDoubleQuote,
    AroundDoubleQuote,
    InnerSingleQuote,
    AroundSingleQuote,
    InnerBacktick,
    AroundBacktick,
};

//EditorAction是在NormalMode下我们的Editor真正收到的指令
//Basic里它只有kind_和motion_;Advanced补齐了计数、操作符、附加字符和寄存器
struct EditorAction {
    ActionKind kind_{ActionKind::None};
    std::optional<Motion> motion_{};          //Move/Operator使用
    std::optional<OperatorKind> operation_{}; //Operator使用
    std::optional<std::size_t> count_{};      //用户输入的计数,nullopt表示没输入
    std::optional<char> character_{};         //r的目标字符、m/`的标记名
    std::optional<char> register_{};          //"a 指定的寄存器
    std::optional<TextObjectKind> textobject_{}; //文本对象(diw/ci(等)
};


class NormalModeParser {
//按键状态机:数字计数、操作符等待motion、g/z前缀、寄存器前缀、mark前缀、r前缀都在这里积累,
//凑成一个完整的EditorAction后再交给Editor执行
public:
    //把用户传入的新的key喂给parser,从parser生成当前的EditorAction,稍后转给Editor执行
    EditorAction Feed(KeyEvent key);

    //当前是否还有未完成的输入(例如只按了d或2)
    bool HasPending() const noexcept;

    //丢弃所有未完成状态,Escape时使用
    void Reset();

    //Editor切换可视模式时同步给parser,让d/c/y在可视模式下直接成为操作符
    void SetVisualMode(bool visual) noexcept;

private:
    enum class Prefix {
        None,
        G,       // g
        Z,       // z
        Mark,    // m
        GotoMark,// `
        Replace, // r
        Register,// "
        TextObject, // i/a(操作符后)
    };

    EditorAction WithMotion(Motion motion);
    EditorAction WithOperation(OperatorKind operation, std::optional<Motion> motion);
    std::optional<std::size_t> TakeCount();
    std::optional<char> TakeRegister();
    void ClearTransient();

    std::size_t count_{0};
    std::size_t operator_count_{0}; //操作符之前的计数,和操作符之后的计数相乘
    Prefix prefix_{Prefix::None};
    std::optional<char> pending_register_;
    std::optional<OperatorKind> pending_operator_;
    bool textobject_inner_{false};
    bool visual_{false};
};

} // namespace sjtu

#endif // MINIVIM_COMMAND_HPP
