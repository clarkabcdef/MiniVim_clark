/*
Registers.hpp
Vim的寄存器:一个无名寄存器 + a~z命名寄存器.
内容用“若干行 + 是否整行”描述:整行寄存器粘贴时按行插入,字符寄存器按字符插入.
*/
#ifndef MINIVIM_REGISTERS_HPP
#define MINIVIM_REGISTERS_HPP

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sjtu {

struct RegisterContent {
    std::vector<std::string> lines_{};
    bool linewise_{false};

    bool Empty() const { return lines_.empty(); }
};

class RegisterFile {
public:
    //写入时总是同时更新无名寄存器;指定了名字再额外写一份到命名寄存器
    void Set(std::optional<char> name, RegisterContent content) {
        unnamed_ = content;
        if (name.has_value()) {
            named_[Normalize(*name)] = std::move(content);
        }
    }

    //读取:指定名字且存在就用命名寄存器,否则用无名寄存器
    RegisterContent Get(std::optional<char> name) const {
        if (name.has_value()) {
            const auto iterator = named_.find(Normalize(*name));
            if (iterator != named_.end()) {
                return iterator->second;
            }
        }
        return unnamed_;
    }

private:
    //大写寄存器在Vim里表示“追加”,这里先按同名的小写寄存器处理
    static char Normalize(char name) {
        if (name >= 'A' && name <= 'Z') {
            return static_cast<char>(name - 'A' + 'a');
        }
        return name;
    }

    RegisterContent unnamed_{};
    std::map<char, RegisterContent> named_{};
};

} // namespace sjtu

#endif // MINIVIM_REGISTERS_HPP
