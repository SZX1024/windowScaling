#include "expr.h"

#include <cmath>
#include <cstdlib>
#include <string>

namespace magpiefx {
namespace {

const char* variableName(int index)
{
    switch (index) {
    case 0:
        return "INPUT_WIDTH";
    case 1:
        return "INPUT_HEIGHT";
    case 2:
        return "OUTPUT_WIDTH";
    case 3:
        return "OUTPUT_HEIGHT";
    default:
        return "?";
    }
}

int variableIndex(const std::string& name)
{
    if (name == "INPUT_WIDTH") {
        return 0;
    }
    if (name == "INPUT_HEIGHT") {
        return 1;
    }
    if (name == "OUTPUT_WIDTH") {
        return 2;
    }
    if (name == "OUTPUT_HEIGHT") {
        return 3;
    }
    return -1;
}

bool isIdentifierStart(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool isIdentifierChar(char c)
{
    return isIdentifierStart(c) || (c >= '0' && c <= '9');
}

bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

struct Token {
    enum class Kind {
        Number,
        Identifier,
        Plus,
        Minus,
        UnaryMinus,
        Star,
        Slash,
        LParen,
        RParen,
        End,
    };
    Kind kind = Kind::End;
    double number = 0.0;
    std::string identifier;
    int pos = 0;
};

class Lexer {
public:
    explicit Lexer(std::string_view text)
        : m_text(text)
    {
    }

    bool next(Token* token, std::string* error)
    {
        while (m_index < m_text.size()) {
            const char c = m_text[m_index];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++m_index;
                continue;
            }
            break;
        }

        token->pos = static_cast<int>(m_index);
        if (m_index >= m_text.size()) {
            token->kind = Token::Kind::End;
            return true;
        }

        const char c = m_text[m_index];
        switch (c) {
        case '+':
            token->kind = Token::Kind::Plus;
            ++m_index;
            return true;
        case '-':
            token->kind = Token::Kind::Minus;
            ++m_index;
            return true;
        case '*':
            token->kind = Token::Kind::Star;
            ++m_index;
            return true;
        case '/':
            token->kind = Token::Kind::Slash;
            ++m_index;
            return true;
        case '(':
            token->kind = Token::Kind::LParen;
            ++m_index;
            return true;
        case ')':
            token->kind = Token::Kind::RParen;
            ++m_index;
            return true;
        default:
            break;
        }

        if (isDigit(c) || (c == '.' && m_index + 1 < m_text.size() && isDigit(m_text[m_index + 1]))) {
            const std::size_t begin = m_index;
            bool seenDot = false;
            while (m_index < m_text.size()) {
                const char d = m_text[m_index];
                if (isDigit(d)) {
                    ++m_index;
                } else if (d == '.' && !seenDot) {
                    seenDot = true;
                    ++m_index;
                } else {
                    break;
                }
            }
            const std::string literal(m_text.substr(begin, m_index - begin));
            token->kind = Token::Kind::Number;
            token->number = std::strtod(literal.c_str(), nullptr);
            return true;
        }

        if (isIdentifierStart(c)) {
            const std::size_t begin = m_index;
            while (m_index < m_text.size() && isIdentifierChar(m_text[m_index])) {
                ++m_index;
            }
            token->kind = Token::Kind::Identifier;
            token->identifier = std::string(m_text.substr(begin, m_index - begin));
            return true;
        }

        if (error) {
            *error = "无法识别的字符 '" + std::string(1, c) + "'（位置 " + std::to_string(m_index) + "）";
        }
        return false;
    }

private:
    std::string_view m_text;
    std::size_t m_index = 0;
};

int precedence(Token::Kind kind)
{
    switch (kind) {
    case Token::Kind::UnaryMinus:
        return 3;
    case Token::Kind::Plus:
    case Token::Kind::Minus:
        return 1;
    case Token::Kind::Star:
    case Token::Kind::Slash:
        return 2;
    default:
        return 0;
    }
}

void emit(std::vector<Expr::Instr>* code, Token::Kind kind)
{
    Expr::Instr instr;
    switch (kind) {
    case Token::Kind::Plus:
        instr.op = Expr::Op::Add;
        break;
    case Token::Kind::Minus:
        instr.op = Expr::Op::Sub;
        break;
    case Token::Kind::Star:
        instr.op = Expr::Op::Mul;
        break;
    case Token::Kind::Slash:
        instr.op = Expr::Op::Div;
        break;
    default:
        instr.op = Expr::Op::Negate;
        break;
    }
    code->push_back(instr);
}

bool compile(std::string_view text, std::vector<Expr::Instr>* code, std::string* error)
{
    Lexer lexer(text);
    std::vector<Token> operators;
    bool expectOperand = true;

    for (;;) {
        Token token;
        if (!lexer.next(&token, error)) {
            return false;
        }
        if (token.kind == Token::Kind::End) {
            break;
        }

        if (expectOperand) {
            if (token.kind == Token::Kind::Number) {
                Expr::Instr instr;
                instr.op = Expr::Op::Number;
                instr.number = token.number;
                code->push_back(instr);
                expectOperand = false;
            } else if (token.kind == Token::Kind::Identifier) {
                const int var = variableIndex(token.identifier);
                if (var < 0) {
                    if (error) {
                        *error = "未知标识符 '" + token.identifier + "'（位置 " + std::to_string(token.pos) + "）";
                    }
                    return false;
                }
                Expr::Instr instr;
                instr.op = Expr::Op::Variable;
                instr.variable = var;
                code->push_back(instr);
                expectOperand = false;
            } else if (token.kind == Token::Kind::Minus) {
                token.kind = Token::Kind::UnaryMinus;
                operators.push_back(token);
            } else if (token.kind == Token::Kind::Plus) {
                // 一元正号：忽略
            } else if (token.kind == Token::Kind::LParen) {
                operators.push_back(token);
            } else {
                if (error) {
                    *error = "此处需要一个数字或变量（位置 " + std::to_string(token.pos) + "）";
                }
                return false;
            }
            continue;
        }

        if (token.kind == Token::Kind::Plus || token.kind == Token::Kind::Minus
            || token.kind == Token::Kind::Star || token.kind == Token::Kind::Slash) {
            while (!operators.empty() && operators.back().kind != Token::Kind::LParen
                   && precedence(operators.back().kind) >= precedence(token.kind)) {
                emit(code, operators.back().kind);
                operators.pop_back();
            }
            operators.push_back(token);
            expectOperand = true;
            continue;
        }

        if (token.kind == Token::Kind::RParen) {
            while (!operators.empty() && operators.back().kind != Token::Kind::LParen) {
                emit(code, operators.back().kind);
                operators.pop_back();
            }
            if (operators.empty()) {
                if (error) {
                    *error = "多余的右括号（位置 " + std::to_string(token.pos) + "）";
                }
                return false;
            }
            operators.pop_back(); // LParen
            continue;
        }

        if (error) {
            *error = "多余的记号（位置 " + std::to_string(token.pos) + "）";
        }
        return false;
    }

    if (code->empty()) {
        if (error) {
            *error = "表达式为空";
        }
        return false;
    }
    if (expectOperand) {
        if (error) {
            *error = "表达式不完整";
        }
        return false;
    }

    while (!operators.empty()) {
        if (operators.back().kind == Token::Kind::LParen) {
            if (error) {
                *error = "缺少右括号";
            }
            return false;
        }
        emit(code, operators.back().kind);
        operators.pop_back();
    }

    return true;
}

} // namespace

Expr Expr::parse(std::string_view text, std::string* error)
{
    Expr expr;
    expr.m_text.assign(text);
    if (!compile(text, &expr.m_code, error)) {
        expr.m_valid = false;
        return expr;
    }
    expr.m_valid = true;
    return expr;
}

ExprResult Expr::evaluate(const ExprContext& context) const
{
    ExprResult result;
    if (!m_valid) {
        result.error = "表达式无效";
        return result;
    }

    std::vector<double> stack;
    stack.reserve(m_code.size());
    for (std::size_t i = 0; i < m_code.size(); ++i) {
        const Instr& instr = m_code[i];
        switch (instr.op) {
        case Op::Number:
            stack.push_back(instr.number);
            break;
        case Op::Variable: {
            const bool available = instr.variable == 0 || instr.variable == 1 ? context.hasInput : context.hasOutput;
            if (!available) {
                result.error = std::string("变量 ") + variableName(instr.variable) + " 在此时不可用";
                result.errorPos = static_cast<int>(i);
                return result;
            }
            double value = 0.0;
            switch (instr.variable) {
            case 0:
                value = context.inputWidth;
                break;
            case 1:
                value = context.inputHeight;
                break;
            case 2:
                value = context.outputWidth;
                break;
            default:
                value = context.outputHeight;
                break;
            }
            stack.push_back(value);
            break;
        }
        case Op::Negate:
            if (stack.empty()) {
                result.error = "表达式不完整";
                return result;
            }
            stack.back() = -stack.back();
            break;
        case Op::Add:
        case Op::Sub:
        case Op::Mul:
        case Op::Div: {
            if (stack.size() < 2) {
                result.error = "表达式不完整";
                return result;
            }
            const double rhs = stack.back();
            stack.pop_back();
            const double lhs = stack.back();
            switch (instr.op) {
            case Op::Add:
                stack.back() = lhs + rhs;
                break;
            case Op::Sub:
                stack.back() = lhs - rhs;
                break;
            case Op::Mul:
                stack.back() = lhs * rhs;
                break;
            default:
                if (std::fabs(rhs) < 1e-12) {
                    result.error = "除零";
                    result.errorPos = static_cast<int>(i);
                    return result;
                }
                stack.back() = lhs / rhs;
                break;
            }
            break;
        }
        }
    }

    if (stack.size() != 1 || !std::isfinite(stack.back())) {
        result.error = "表达式结果无效";
        return result;
    }
    result.ok = true;
    result.value = stack.back();
    return result;
}

ExprResult evaluateExpr(std::string_view text, const ExprContext& context)
{
    std::string error;
    const Expr expr = Expr::parse(text, &error);
    if (!expr.valid()) {
        ExprResult result;
        result.error = error.empty() ? std::string("表达式无效") : error;
        return result;
    }
    return expr.evaluate(context);
}

} // namespace magpiefx
