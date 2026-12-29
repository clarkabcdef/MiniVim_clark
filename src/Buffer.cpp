#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <utility>

#include "Buffer.hpp"

namespace sjtu {

Buffer::Buffer(const std::filesystem::path& path){
    path_ = path; //记住打开的文件路径,后面Save和GetDisplayName都要用
    if (path.empty()) {
        lines_.push_back("");
        empty_file_ = true;
    } else {
        std::ifstream file(path);
        if (!file.is_open()) {
            lines_.push_back("");
            empty_file_ = true;
        } else {
            bool read_any = false;
            std::string line;
            while (std::getline(file, line)) {
                lines_.push_back(line);
                read_any = true;
            }
            if (lines_.empty()) {
                lines_.push_back("");
            }
            empty_file_ = !read_any;
        }
    }
}

Buffer::Buffer(std::vector<std::string> lines, std::filesystem::path path) {
    //从lines构造Buffer,并设置path为文件路径
    lines_ = std::move(lines);
    path_ = std::move(path);
    if (lines_.empty()) {
        lines_.push_back("");
    }
    empty_file_ = lines_.size() == 1 && lines_[0].empty();
}

std::size_t Buffer::GetLineCount() const {
    //返回文件行数
    return lines_.size();
}

const std::string& Buffer::GetLineAt(std::size_t row) const {
    //返回第row行的内容
    return lines_.at(row); //使用at()可以自动进行越界检查!!!
}


std::string Buffer::GetDisplayName() const {
    //返回文件名,若是新文件,返回"[No Name]"
    if (path_.empty()) {
        return "[No Name]";
    }
    return path_.filename().string();//.string()用于将std::filesystem::path转换为std::string
}

bool Buffer::IsModified() const {
    //返回文件和上次保存比起来是否被修改过
    return is_modified_;
}

void Buffer::InsertCharacter(std::size_t row, std::size_t column, char value) {
    //在第row行第col列插入一个value, 注意越界检查
    if (row >= lines_.size())    return; //越界检查
    if (column > lines_[row].size()) return; //越界检查可以在行尾插入字符

    lines_[row].insert(lines_[row].begin() + column, value);
    MarkChanged(row); //标记文件已被修改!!!
}

void Buffer::EraseCharacter(std::size_t row, std::size_t column) {
   //在第row行第col列删除一个value
    if (row >= lines_.size())    return; //越界检查
    if (column >= lines_[row].size()) return; //越界检查

    lines_[row].erase(lines_[row].begin() + column);
    MarkChanged(row); //标记文件已被修改!!!
}

void Buffer::SplitLine(std::size_t row, std::size_t column) {
    //在第row行第col列分割,即在此处敲了回车键
    if (row >= lines_.size())    return; //越界检查
    if (column > lines_[row].size()) return;

    std::string current_line = lines_[row];
    std::string next_line = current_line.substr(column); //获取分割后的新行;substr(起始位置，长度)
    lines_[row] = current_line.substr(0, column); //保留分割前的部分
    lines_.insert(lines_.begin() + row + 1, next_line); //在当前行下方插入新行
    MarkChanged(row); //标记文件已被修改!!!
}

void Buffer::JoinLine(std::size_t row) {
    //把第row + 1行合并进第row行
    if (row + 1 >= lines_.size()) return; //越界检查

    lines_[row] += lines_[row + 1]; //将下一行内容追加到当前行
    lines_.erase(lines_.begin() + row + 1); //删除下一行
    MarkChanged(row);
}

void Buffer::Save() {
    //把文件内容保存, 直接调用WriteTo方法
    WriteTo(path_);
    is_modified_ = false; //标记文件已保存
    if (!(lines_.size() == 1 && lines_[0].empty())) {
        empty_file_ = false;
    }
}

void Buffer::SaveAs(const std::filesystem::path& path) {
    WriteTo(path);
    //Vim中只有“无名缓冲区”第一次命名写入才会改变当前文件名;
    //已有文件名时 :w other 只是另存一份,当前文件名保持不变
    if (path_.empty()) {
        path_ = path;
    }
    is_modified_ = false; //标记文件已保存
    if (!(lines_.size() == 1 && lines_[0].empty())) {
        empty_file_ = false;
    }
}


void Buffer::WriteTo(const std::filesystem::path& path) const {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs.is_open()) {
        throw std::runtime_error("Failed to open file for writing: " + path.string());
    }

    // 只有“本来就是0字节、且没有被修改过”的空缓冲区才写0字节;
    // 一个真正的空行(文件内容是"\n")要原样保留
    if (lines_.size() == 1 && lines_[0].empty() && empty_file_ && !is_modified_) {
        return;
    }

    // 根据助教要求，每行后面都跟一个换行符
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        ofs << lines_[i] << '\n';
    }
}

//Advanced新增的接口

void Buffer::MarkChanged(std::size_t row) {
    is_modified_ = true;
    ++change_count_;
    last_changed_row_ = row;
}

std::vector<std::string> Buffer::GetLines() const { return lines_; }

void Buffer::RestoreLines(std::vector<std::string> lines, bool modified) {
    if (lines.empty()) {
        lines.push_back("");
    }
    lines_ = std::move(lines);
    is_modified_ = modified;
    ++change_count_;
    last_changed_row_ = 0;
}

void Buffer::SetLineText(std::size_t row, std::string text) {
    if (row >= lines_.size()) {
        return;
    }
    lines_[row] = std::move(text);
    MarkChanged(row);
}

void Buffer::SetCharacter(std::size_t row, std::size_t column, char value) {
    if (row >= lines_.size() || column >= lines_[row].size()) {
        return;
    }
    lines_[row][column] = value;
    MarkChanged(row);
}

void Buffer::InsertLine(std::size_t row, std::string text) {
    if (row > lines_.size()) {
        row = lines_.size();
    }
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(row), std::move(text));
    MarkChanged(row);
}

void Buffer::DeleteLineRange(std::size_t row, std::size_t count) {
    if (row >= lines_.size() || count == 0) {
        return;
    }
    const std::size_t end = std::min(row + count, lines_.size());
    lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(row),
                 lines_.begin() + static_cast<std::ptrdiff_t>(end));
    if (lines_.empty()) {
        lines_.push_back("");
    }
    MarkChanged(row < lines_.size() ? row : lines_.size() - 1);
}

std::string Buffer::GetCharwiseText(const TextRange& range) const {
    if (lines_.empty()) {
        return {};
    }
    Position begin = range.begin_;
    Position end = range.end_;
    if (begin.row_ >= lines_.size()) {
        return {};
    }
    if (end.row_ >= lines_.size()) {
        end = Position{lines_.size() - 1, lines_.back().size()};
    }
    begin.column_ = std::min(begin.column_, lines_[begin.row_].size());
    end.column_ = std::min(end.column_, lines_[end.row_].size());

    if (begin.row_ == end.row_) {
        if (end.column_ <= begin.column_) {
            return {};
        }
        return lines_[begin.row_].substr(begin.column_, end.column_ - begin.column_);
    }

    std::string text = lines_[begin.row_].substr(begin.column_);
    for (std::size_t row = begin.row_ + 1; row < end.row_; ++row) {
        text += '\n';
        text += lines_[row];
    }
    text += '\n';
    text += lines_[end.row_].substr(0, end.column_);
    return text;
}

void Buffer::DeleteText(const TextRange& range) {
    if (lines_.empty()) {
        return;
    }
    if (range.linewise_) {
        const std::size_t begin = std::min(range.begin_.row_, lines_.size());
        const std::size_t end = std::min(range.end_.row_, lines_.size());
        if (end <= begin) {
            return;
        }
        lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(begin),
                     lines_.begin() + static_cast<std::ptrdiff_t>(end));
        if (lines_.empty()) {
            lines_.push_back("");
        }
        MarkChanged(begin < lines_.size() ? begin : lines_.size() - 1);
        return;
    }

    Position begin = range.begin_;
    Position end = range.end_;
    if (begin.row_ >= lines_.size()) {
        return;
    }
    begin.column_ = std::min(begin.column_, lines_[begin.row_].size());
    if (end.row_ >= lines_.size()) {
        end = Position{lines_.size() - 1, lines_.back().size()};
    }
    end.column_ = std::min(end.column_, lines_[end.row_].size());

    if (begin.row_ == end.row_) {
        if (end.column_ <= begin.column_) {
            return;
        }
        lines_[begin.row_].erase(begin.column_, end.column_ - begin.column_);
        MarkChanged(begin.row_);
        return;
    }

    std::string merged = lines_[begin.row_].substr(0, begin.column_) +
                         lines_[end.row_].substr(end.column_);
    lines_[begin.row_] = std::move(merged);
    lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(begin.row_ + 1),
                 lines_.begin() + static_cast<std::ptrdiff_t>(end.row_ + 1));
    MarkChanged(begin.row_);
}

void Buffer::InsertTextAt(Position position, const std::string& text) {
    if (lines_.empty()) {
        lines_.push_back("");
    }
    if (position.row_ >= lines_.size()) {
        position.row_ = lines_.size() - 1;
    }
    std::string& line = lines_[position.row_];
    if (position.column_ > line.size()) {
        position.column_ = line.size();
    }

    std::vector<std::string> parts;
    std::string current;
    for (char value : text) {
        if (value == '\n') {
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(value);
        }
    }
    parts.push_back(current);

    if (parts.size() == 1) {
        line.insert(position.column_, parts[0]);
        MarkChanged(position.row_);
        return;
    }

    const std::string tail = line.substr(position.column_);
    line = line.substr(0, position.column_) + parts[0];
    for (std::size_t i = 1; i + 1 < parts.size(); ++i) {
        lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(position.row_ + i), parts[i]);
    }
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(position.row_ + parts.size() - 1),
                  parts.back() + tail);
    MarkChanged(position.row_);
}

std::size_t Buffer::GetChangeCount() const { return change_count_; }

std::size_t Buffer::GetLastChangedRow() const { return last_changed_row_; }

} // namespace sjtu
