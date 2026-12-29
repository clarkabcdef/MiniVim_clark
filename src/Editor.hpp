/*
Editor.hpp
Editor负责协调各个模块,保存当前模式,并根据输入调用Buffer和Window完成编辑.
你可以沿着Run -> ProcessKey -> 各模式的处理函数阅读程序,再看RefreshScreen如何把结果显示出来.
*/
#ifndef MINIVIM_EDITOR_HPP
#define MINIVIM_EDITOR_HPP

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Buffer.hpp"
#include "Command.hpp"
#include "Registers.hpp"
#include "Renderer.hpp"
#include "Terminal.hpp"
#include "Types.hpp"
#include "Window.hpp"


namespace sjtu {

class Editor {

public:
    explicit Editor(const std::filesystem::path& path = {});

    //编辑器的主循环,直到用户要求退出
    void Run();
    bool IsRunning() const noexcept;

private:
    //撤销栈里保存的一整份状态:内容、modified标记和光标
    struct Snapshot {
        std::vector<std::string> lines_{};
        bool modified_{false};
        Position cursor_{};
    };

    //U使用的“最近修改行”的原始内容
    struct LineUndo {
        std::size_t row_{0};
        std::size_t line_count_{0};
        std::string text_{};
        bool valid_{false};
    };

    //屏幕刷新,生成新的一*帧*,在Run循环中第一个调用
    void RefreshScreen();

    //总执行逻辑,根据Key和Mode分发给下属函数来处理
    void ProcessKey(KeyEvent key);

    void HandleNormal(KeyEvent key);
    void HandleVisual(KeyEvent key);
    void Execute(const EditorAction& action);

    void BeginInsertCommand(const EditorAction& action);
    void EnterInsert(Position position, ActionKind kind, std::size_t count);
    void LeaveInsert();
    void HandleInsert(KeyEvent key);
    void ReplayInsertSession();

    void HandleCommandLine(KeyEvent key);
    void ExecuteCommandLine();
    void LeaveCommandLine();
    bool SaveBuffer(const std::filesystem::path& path = {});

    //搜索
    void ExecuteSearchPrompt();
    bool SearchFromCursor(char direction, const std::string& pattern, std::size_t count);
    bool IsSearching() const noexcept { return searching_; }
    char GetCommandPrefix() const noexcept { return searching_ ? search_prefix_ : ':'; }

    //Advanced专用
    void EnterVisual();
    void LeaveVisual();

    void ApplyOperator(const EditorAction& action);
    void ApplyOperatorToRange(OperatorKind operation, const TextRange& range, std::optional<char> reg);
    TextRange RangeForMotion(const EditorAction& action);
    TextRange RangeForVisual(std::size_t count);
    TextRange RangeForTextObject(TextObjectKind kind, std::size_t count);
    RegisterContent ExtractRange(const TextRange& range) const;
    void PlaceCursor(Position position);

    void DeleteCharacters(std::size_t count, bool before, std::optional<char> reg);
    void ReplaceCharacters(char value, std::size_t count);
    void Paste(std::size_t count, bool after, std::optional<char> reg);
    void JoinLines(std::size_t count);
    void ToggleCaseNormal(std::size_t count);
    void ToggleCaseRange(const TextRange& range);
    void ShiftLines(const TextRange& range, bool right);

    void Undo(std::size_t count);
    void Redo(std::size_t count);
    void UndoLineChange();
    void RepeatLastChange(std::optional<std::size_t> count);
    std::vector<KeyEvent> BuildReplayKeys(std::optional<std::size_t> count) const;

    void ShiftMarksForInsertedLines(std::size_t row, std::size_t count);
    void AdjustMarksForSplit(std::size_t row, std::size_t column);
    void AdjustMarksForJoin(std::size_t row, std::size_t joined_length);

    void BeginChange();
    void EndChange();
    Snapshot Capture() const;
    void Restore(const Snapshot& snapshot);
    void FinishCommand();
    void ReplayKeys(const std::vector<KeyEvent>& keys);

    Buffer buffer_; //文件的实际内容
    Terminal terminal_; //读取按键,向终端输出,管理终端设置
    Window window_; //光标和当前可见区域
    Renderer renderer_; //根据内容和状态生成要输出的画面
    NormalModeParser normal_parser_; //把Normal模式的按键转换成EditorAction

    Mode mode_{Mode::Normal}; //当前编辑模式
    std::string command_; //命令行模式下已经输入的内容,不含开头的冒号
    std::string message_; //底部的提示或错误信息
    bool running_{true}; //设为false后结束主循环

    bool searching_{false}; //当前命令行输入是搜索串而不是:命令
    char search_prefix_{'/'};
    std::string search_pattern_{};
    char search_direction_{'/'};
    std::size_t search_count_{1};

    RegisterFile registers_{}; //寄存器
    std::map<char, Position> marks_{}; //m/` 设置的标记
    Position visual_anchor_{}; //可视模式的起点

    std::vector<Snapshot> undo_stack_{};
    std::vector<Snapshot> redo_stack_{};
    std::optional<Snapshot> pending_snapshot_{}; //命令开始时的快照,命令结束才决定是否入栈
    std::size_t pending_change_base_{0};
    Position pending_undo_cursor_{}; //撤销后光标应回到的“修改起点”
    LineUndo line_undo_{};

    std::vector<KeyEvent> command_keys_{};      //当前命令已经按下的键,用于记录“最后一次修改”
    std::vector<KeyEvent> last_change_keys_{};  //. 重放用
    std::vector<std::string> command_start_lines_{}; //命令开始时的内容,用来判断是否净改动
    std::size_t command_change_base_{0};
    std::size_t replay_depth_{0};               //重放时不再记录新的“最后一次修改”
    std::size_t suspend_change_depth_{0};       //. 连续重放时只产生一个撤销节点
    bool repeat_running_{false};
    bool suppress_record_{false};               //撤销/重做这类命令不更新“最后一次修改”
    bool yank_absolute_motion_{false};          //ygg这类绝对motion的yank,光标按motion落点走
    bool textobject_invalid_{false};            //文本对象找不到/空内含块时整条命令失败

    std::vector<KeyEvent> insert_keys_{};       //插入模式中按下的键,用于插入计数重放
    std::size_t insert_count_{1};
    ActionKind insert_kind_{ActionKind::InsertBefore};
    std::size_t insert_change_base_{0};
};

} // namespace sjtu

#endif // MINIVIM_EDITOR_HPP
