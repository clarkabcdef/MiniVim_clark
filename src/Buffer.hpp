#ifndef MINIVIM_BUFFER_HPP
#define MINIVIM_BUFFER_HPP

#include <filesystem>
#include <string>
#include <vector>
#include "Types.hpp"

namespace sjtu {

class Buffer {
/*
Buffer.cpp
Buffer即缓冲区.在我们的MiniVim中,Buffer是用来存储文件的实际内容的
我们保证在Buffer中只含有可打印字符,即[0x20, 0x7E]以及\t
我们约定,当你MiniVim打开一个不含有内容的文件时,不应该让lines_.empty(),而应该让lines含有一个空的string作为占位.即表明文件当前只有一行且是空行
*/
public:
    explicit Buffer(const std::filesystem::path& path = {});
    explicit Buffer(std::vector<std::string> lines, std::filesystem::path path = {});//构造函数

    std::size_t GetLineCount() const;
    const std::string& GetLineAt(std::size_t row) const;//返回引用
    std::string GetDisplayName() const;//获取当前Buffer的显示名称,即文件名或[No Name]
    bool IsModified() const ;//判断当前Buffer是否被修改过,即是否需要保存

    void InsertCharacter(std::size_t row, std::size_t column, char value);
    void EraseCharacter(std::size_t row, std::size_t column);
    void SplitLine(std::size_t row, std::size_t column);
    void JoinLine(std::size_t row);
    void Save();
    void SaveAs(const std::filesystem::path& path);

    //Advanced新增:给操作符、撤销和寄存器使用的底层接口
    std::vector<std::string> GetLines() const;                       //整份内容的拷贝,用于快照
    void RestoreLines(std::vector<std::string> lines, bool modified); //撤销时整体恢复
    void SetLineText(std::size_t row, std::string text);              //替换整行
    void SetCharacter(std::size_t row, std::size_t column, char value);//替换单个字符,r使用
    void InsertLine(std::size_t row, std::string text = {});          //在row处插入一行(o/O/p使用)
    void DeleteLineRange(std::size_t row, std::size_t count);         //删除连续若干行(dd/p使用)
    std::string GetCharwiseText(const TextRange& range) const;        //取出一个字符区间的文本
    void DeleteText(const TextRange& range);                          //删除一个区间(字符或整行)
    void InsertTextAt(Position position, const std::string& text);    //在插入位置写入可能含\n的文本
    std::size_t GetChangeCount() const;                               //修改计数,用于判断命令是否真的改了内容
    std::size_t GetLastChangedRow() const;                            //最近一次修改涉及的行,U使用

private:
    void WriteTo(const std::filesystem::path& path) const;
    void MarkChanged(std::size_t row);

    std::vector<std::string> lines_; //文件每行的字符内容,不包含末尾换行符
    std::filesystem::path path_;    //打开文件的路径
    bool is_modified_ = false;      //文件是否被修改过,即是否需要保存
    bool empty_file_ = true;        //打开时文件是否真的是0字节(用来区分空文件和只有一个空行)
    std::size_t change_count_ = 0;  //从启动到现在的修改次数
    std::size_t last_changed_row_ = 0; //最近一次修改所在的行
};

} // namespace sjtu

#endif // MINIVIM_BUFFER_HPP
