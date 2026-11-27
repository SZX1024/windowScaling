#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace magpiefx {

//! 尺寸表达式求值上下文。input/output 可用性决定变量是否可引用。
struct ExprContext {
    double inputWidth = 0.0;
    double inputHeight = 0.0;
    double outputWidth = 0.0;
    double outputHeight = 0.0;
    bool hasInput = false;
    bool hasOutput = false;
};

struct ExprResult {
    bool ok = false;
    double value = 0.0;
    std::string error;
    int errorPos = -1;
};

//! 尺寸表达式：+ - * / ( )、十进制数、INPUT_WIDTH/INPUT_HEIGHT/OUTPUT_WIDTH/OUTPUT_HEIGHT。
//! 先 parse（只做词法/语法/标识符校验），再 evaluate（可带真实尺寸）。
class Expr {
public:
    //! 内部表示（RPN），公开仅为便于无依赖实现，不要依赖其语义。
    enum class Op {
        Number,
        Variable,
        Add,
        Sub,
        Mul,
        Div,
        Negate,
    };

    struct Instr {
        Op op = Op::Number;
        double number = 0.0;
        int variable = -1;
    };

    Expr() = default;

    static Expr parse(std::string_view text, std::string* error);

    bool valid() const { return m_valid; }
    const std::string& text() const { return m_text; }

    ExprResult evaluate(const ExprContext& context) const;

private:
    std::string m_text;
    std::vector<Instr> m_code;
    bool m_valid = false;
};

//! 便捷入口：解析 + 求值。
ExprResult evaluateExpr(std::string_view text, const ExprContext& context);

} // namespace magpiefx
