#include "parser.h"

#include "expr.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QChar>

#include <algorithm>
#include <QStandardPaths>
#include <QStringList>

namespace magpiefx {
namespace {

QString stripNumber(const QString& value)
{
    const QString trimmed = value.trimmed();
    return trimmed;
}

bool parseDouble(const QString& value, double* out)
{
    bool ok = false;
    const double parsed = stripNumber(value).toDouble(&ok);
    if (!ok) {
        return false;
    }
    *out = parsed;
    return true;
}

bool parseInt(const QString& value, int* out)
{
    bool ok = false;
    const int parsed = stripNumber(value).toInt(&ok);
    if (!ok) {
        return false;
    }
    *out = parsed;
    return true;
}

QStringList splitList(const QString& value)
{
    QStringList result;
    for (const QString& part : value.split(QLatin1Char(','))) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) {
            result.append(trimmed);
        }
    }
    return result;
}

enum class Section {
    Top,
    Param,
    Texture,
    Sampler,
    Pass,
    Common,
};

struct PendingParam {
    int line = 0;
    QString label;
    bool hasDefault = false;
    bool hasMin = false;
    bool hasMax = false;
    bool hasStep = false;
    double def = 0.0;
    double min = 0.0;
    double max = 0.0;
    double step = 0.0;
};

struct PendingTexture {
    int line = 0;
    QString width;
    QString height;
    QString format;
    QString source;
};

struct PendingSampler {
    int line = 0;
    QString filter;
    QString address;
    QString texture;
};

class Parser {
public:
    Parser(const QString& text, const QString& file, bool headerOnly)
        : m_file(file)
        , m_headerOnly(headerOnly)
    {
        const QStringList split = text.split(QLatin1Char('\n'));
        for (QString line : split) {
            if (line.endsWith(QLatin1Char('\r'))) {
                line.chop(1);
            }
            m_lines.append(line);
        }
        if (!m_lines.isEmpty() && m_lines.first().startsWith(QChar(0xFEFF))) {
            m_lines[0].remove(0, 1);
        }
    }

    ParseResult run(EffectDesc* out)
    {
        m_desc.name.clear();
        m_desc.sourcePath = m_file;
        m_desc.sourceHash = hashSource(m_lines.join(QLatin1Char('\n')));

        for (int i = 0; i < m_lines.size(); ++i) {
            const QString& raw = m_lines[i];
            const int lineNo = i + 1;
            QString directive;

            if (isDirective(raw, &directive)) {
                if (!handleDirective(directive, lineNo)) {
                    // 严重错误：停止扫描，但保留已收集的错误
                    break;
                }
                if (m_stopped) {
                    break;
                }
                continue;
            }

            if (raw.trimmed().isEmpty()) {
                if (m_section == Section::Common) {
                    m_commonLines.append(QString());
                } else if (m_section == Section::Pass && m_passBodyStarted) {
                    m_passLines.append(QString());
                }
                continue;
            }

            handleContent(raw, lineNo);
        }

        closeSection(Section::Top, m_lines.size());

        validateAll();

        // 不做 trim：保留空行才能把生成源码行号映射回源文件
        m_desc.common = m_commonLines.join(QLatin1Char('\n'));
        m_desc.commonLine = m_commonStartLine;

        if (out) {
            *out = m_desc;
        }

        m_result.ok = m_result.errors.isEmpty();
        return m_result;
    }

private:
    bool isDirective(const QString& text, QString* body) const
    {
        const QString trimmed = text.trimmed();
        if (!trimmed.startsWith(QLatin1String("//!"))) {
            return false;
        }
        *body = trimmed.mid(3).trimmed();
        return true;
    }

    void error(int line, const QString& message)
    {
        ParseError e;
        e.line = line;
        e.file = m_file;
        e.message = message;
        m_result.errors.append(e);
    }

    bool beginSection(Section next, int line)
    {
        if (!closeSection(next, line)) {
            return false;
        }
        m_section = next;
        m_sectionLine = line;
        return true;
    }

    //! 关闭当前块。next 表示接下来要进入的块；Top 表示文件结束。
    bool closeSection(Section next, int line)
    {
        switch (m_section) {
        case Section::Param:
            error(m_sectionLine, QStringLiteral("//!PARAMETER 块缺少变量声明（例如 float sharpness;）"));
            break;
        case Section::Texture:
            error(m_sectionLine, QStringLiteral("//!TEXTURE 块缺少声明（例如 Texture2D tmp;）"));
            break;
        case Section::Sampler:
            error(m_sectionLine, QStringLiteral("//!SAMPLER 块缺少声明（例如 SamplerState sam;）"));
            break;
        case Section::Pass:
            finalizePass(line);
            break;
        case Section::Common:
            if (m_commonStartLine == 0) {
                m_commonStartLine = m_sectionLine;
            }
            break;
        case Section::Top:
            break;
        }
        m_section = next;
        return true;
    }

    bool handleDirective(const QString& directive, int lineNo)
    {
        const int space = directive.indexOf(QRegularExpression(QStringLiteral("\\s")));
        const QString keyword = (space < 0 ? directive : directive.left(space)).trimmed().toUpper();
        const QString rest = space < 0 ? QString() : directive.mid(space).trimmed();

        if (keyword == QLatin1String("PASS") || keyword == QLatin1String("COMMON")
            || keyword == QLatin1String("PARAMETER") || keyword == QLatin1String("SAMPLER")
            || (keyword == QLatin1String("TEXTURE") && rest.isEmpty())) {
            if (m_headerOnly && keyword == QLatin1String("PASS")) {
                m_stopped = true;
                return true;
            }
            if (m_section == Section::Pass && m_passBodyStarted) {
                if (!beginSection(Section::Top, lineNo)) {
                    return false;
                }
            }
        }

        if (m_section == Section::Pass && m_passBodyStarted) {
            error(lineNo, QStringLiteral("指令 //!%1 必须写在通道代码之前").arg(keyword));
            return true;
        }

        if (keyword == QLatin1String("MAGPIE")) {
            if (rest.compare(QLatin1String("EFFECT"), Qt::CaseInsensitive) != 0) {
                error(lineNo, QStringLiteral("//!MAGPIE 后必须是 EFFECT"));
                return true;
            }
            if (m_sawMagic) {
                error(lineNo, QStringLiteral("重复的 //!MAGPIE EFFECT"));
            }
            m_sawMagic = true;
            m_magicLine = lineNo;
            return true;
        }

        if (keyword == QLatin1String("VERSION")) {
            if (m_sawVersion) {
                error(lineNo, QStringLiteral("重复的 //!VERSION"));
                return true;
            }
            m_sawVersion = true;
            m_versionLine = lineNo;
            int version = 0;
            if (!parseInt(rest, &version)) {
                error(lineNo, QStringLiteral("//!VERSION 的值必须是整数"));
                return true;
            }
            if (version != 1) {
                error(lineNo, QStringLiteral("//!VERSION 必须等于 1（当前为 %1）").arg(version));
            }
            return true;
        }

        if (keyword == QLatin1String("SORT_NAME")) {
            m_desc.sortName = rest;
            return true;
        }

        if (keyword == QLatin1String("CAPABILITY")) {
            if (rest.contains(QLatin1String("FP16"), Qt::CaseInsensitive)) {
                m_desc.fp16 = true;
            }
            return true;
        }

        if (keyword == QLatin1String("PARAMETER")) {
            if (!beginSection(Section::Param, lineNo)) {
                return false;
            }
            m_pendingParam = PendingParam();
            m_pendingParam.line = lineNo;
            return true;
        }

        if (keyword == QLatin1String("TEXTURE")) {
            if (m_section == Section::Sampler && !rest.isEmpty()) {
                if (m_pendingSampler.line == 0) {
                    error(lineNo, QStringLiteral("//!TEXTURE 必须写在 //!SAMPLER 块内"));
                    return true;
                }
                m_pendingSampler.texture = rest;
                return true;
            }
            if (!rest.isEmpty()) {
                error(lineNo, QStringLiteral("//!TEXTURE 不接受参数（采样器绑定请写在 //!SAMPLER 块内）"));
                return true;
            }
            if (!beginSection(Section::Texture, lineNo)) {
                return false;
            }
            m_pendingTexture = PendingTexture();
            m_pendingTexture.line = lineNo;
            return true;
        }

        if (keyword == QLatin1String("SAMPLER")) {
            if (!beginSection(Section::Sampler, lineNo)) {
                return false;
            }
            m_pendingSampler = PendingSampler();
            m_pendingSampler.line = lineNo;
            return true;
        }

        if (keyword == QLatin1String("COMMON")) {
            if (!beginSection(Section::Common, lineNo)) {
                return false;
            }
            m_commonLines.clear();
            m_commonStartLine = lineNo + 1;
            return true;
        }

        if (keyword == QLatin1String("PASS")) {
            if (!beginSection(Section::Pass, lineNo)) {
                return false;
            }
            int index = 0;
            if (!parseInt(rest, &index)) {
                error(lineNo, QStringLiteral("//!PASS 后必须是通道号"));
                return true;
            }
            const int expected = m_desc.passes.size() + 1;
            if (index != expected) {
                error(lineNo, QStringLiteral("通道号必须从 1 连续，期望 //!PASS %1，实际为 %2")
                                  .arg(expected)
                                  .arg(index));
            }
            m_currentPass = EffectPass();
            m_currentPass.index = index;
            m_currentPass.style = QStringLiteral("CS");
            m_passBodyStarted = false;
            m_passLines.clear();
            m_passStartLine = lineNo;
            m_passBodyStartLine = 0;
            return true;
        }

        // 以下都是块内字段指令
        if (keyword == QLatin1String("LABEL") || keyword == QLatin1String("DEFAULT")
            || keyword == QLatin1String("MIN") || keyword == QLatin1String("MAX")
            || keyword == QLatin1String("STEP")) {
            if (m_section != Section::Param) {
                error(lineNo, QStringLiteral("//!%1 只能出现在 //!PARAMETER 块内").arg(keyword));
                return true;
            }
            if (keyword == QLatin1String("LABEL")) {
                m_pendingParam.label = rest;
            } else if (keyword == QLatin1String("DEFAULT")) {
                if (!parseDouble(rest, &m_pendingParam.def)) {
                    error(lineNo, QStringLiteral("//!DEFAULT 的值必须是数字"));
                } else {
                    m_pendingParam.hasDefault = true;
                }
            } else if (keyword == QLatin1String("MIN")) {
                if (!parseDouble(rest, &m_pendingParam.min)) {
                    error(lineNo, QStringLiteral("//!MIN 的值必须是数字"));
                } else {
                    m_pendingParam.hasMin = true;
                }
            } else if (keyword == QLatin1String("MAX")) {
                if (!parseDouble(rest, &m_pendingParam.max)) {
                    error(lineNo, QStringLiteral("//!MAX 的值必须是数字"));
                } else {
                    m_pendingParam.hasMax = true;
                }
            } else {
                if (!parseDouble(rest, &m_pendingParam.step)) {
                    error(lineNo, QStringLiteral("//!STEP 的值必须是数字"));
                } else {
                    m_pendingParam.hasStep = true;
                }
            }
            return true;
        }

        if (keyword == QLatin1String("WIDTH") || keyword == QLatin1String("HEIGHT")
            || keyword == QLatin1String("FORMAT") || keyword == QLatin1String("SOURCE")) {
            if (m_section != Section::Texture) {
                error(lineNo, QStringLiteral("//!%1 只能出现在 //!TEXTURE 块内").arg(keyword));
                return true;
            }
            if (keyword == QLatin1String("WIDTH")) {
                m_pendingTexture.width = rest;
            } else if (keyword == QLatin1String("HEIGHT")) {
                m_pendingTexture.height = rest;
            } else if (keyword == QLatin1String("FORMAT")) {
                m_pendingTexture.format = rest;
            } else {
                m_pendingTexture.source = rest;
            }
            return true;
        }

        if (keyword == QLatin1String("FILTER") || keyword == QLatin1String("ADDRESS")) {
            if (m_section != Section::Sampler) {
                error(lineNo, QStringLiteral("//!%1 只能出现在 //!SAMPLER 块内").arg(keyword));
                return true;
            }
            if (keyword == QLatin1String("FILTER")) {
                m_pendingSampler.filter = rest;
            } else {
                m_pendingSampler.address = rest;
            }
            return true;
        }

        if (keyword == QLatin1String("DESC") || keyword == QLatin1String("STYLE")
            || keyword == QLatin1String("IN") || keyword == QLatin1String("OUT")
            || keyword == QLatin1String("BLOCK_SIZE") || keyword == QLatin1String("NUM_THREADS")) {
            if (m_section != Section::Pass) {
                error(lineNo, QStringLiteral("//!%1 只能出现在 //!PASS 块内").arg(keyword));
                return true;
            }
            if (keyword == QLatin1String("DESC")) {
                m_currentPass.desc = rest;
            } else if (keyword == QLatin1String("STYLE")) {
                const QString style = rest.toUpper();
                if (style != QLatin1String("CS") && style != QLatin1String("PS")) {
                    error(lineNo, QStringLiteral("//!STYLE 只能是 CS 或 PS（当前为 %1）").arg(rest));
                } else {
                    m_currentPass.style = style;
                }
            } else if (keyword == QLatin1String("IN")) {
                m_currentPass.in = splitList(rest);
            } else if (keyword == QLatin1String("OUT")) {
                m_currentPass.out = splitList(rest);
            } else if (keyword == QLatin1String("BLOCK_SIZE")) {
                const QStringList values = splitList(rest);
                int x = 0;
                int y = 0;
                if (values.isEmpty() || !parseInt(values.first(), &x)) {
                    error(lineNo, QStringLiteral("//!BLOCK_SIZE 的值必须是整数"));
                    return true;
                }
                if (values.size() > 1) {
                    if (!parseInt(values.at(1), &y)) {
                        error(lineNo, QStringLiteral("//!BLOCK_SIZE 的值必须是整数"));
                        return true;
                    }
                } else {
                    y = x;
                }
                if (x <= 0 || y <= 0) {
                    error(lineNo, QStringLiteral("//!BLOCK_SIZE 必须为正数"));
                }
                m_currentPass.blockX = x;
                m_currentPass.blockY = y;
            } else {
                const QStringList values = splitList(rest);
                int dims[3] = {1, 1, 1};
                if (values.isEmpty()) {
                    error(lineNo, QStringLiteral("//!NUM_THREADS 至少需要一个值"));
                    return true;
                }
                for (int d = 0; d < 3 && d < values.size(); ++d) {
                    if (!parseInt(values.at(d), &dims[d])) {
                        error(lineNo, QStringLiteral("//!NUM_THREADS 的值必须是整数"));
                        return true;
                    }
                }
                if (dims[0] <= 0 || dims[1] <= 0 || dims[2] <= 0) {
                    error(lineNo, QStringLiteral("//!NUM_THREADS 必须为正数"));
                }
                m_currentPass.threadsX = dims[0];
                m_currentPass.threadsY = dims[1];
                m_currentPass.threadsZ = dims[2];
            }
            return true;
        }

        error(lineNo, QStringLiteral("未知指令 //!%1").arg(keyword));
        return true;
    }

    void handleContent(const QString& line, int lineNo)
    {
        if (m_section != Section::Pass && m_section != Section::Common
            && line.trimmed().startsWith(QLatin1String("//"))) {
            return;
        }
        switch (m_section) {
        case Section::Param:
            finalizeParam(line, lineNo);
            return;
        case Section::Texture:
            finalizeTexture(line, lineNo);
            return;
        case Section::Sampler:
            finalizeSampler(line, lineNo);
            return;
        case Section::Pass:
            if (!m_passBodyStarted) {
                m_passBodyStarted = true;
                m_passBodyStartLine = lineNo;
            }
            m_passLines.append(line);
            return;
        case Section::Common:
            m_commonLines.append(line);
            return;
        case Section::Top:
            error(lineNo, QStringLiteral("无法识别的内容（必须写在 //!PARAMETER / //!TEXTURE / //!SAMPLER / //!PASS / //!COMMON 块内）"));
            return;
        }
    }

    void finalizeParam(const QString& line, int lineNo)
    {
        static const QRegularExpression pattern(
            QStringLiteral("^(float|int)\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*;"));
        const QRegularExpressionMatch match = pattern.match(line.trimmed());
        if (!match.hasMatch()) {
            error(lineNo, QStringLiteral("参数声明必须是 float 或 int 变量（例如 float sharpness;）"));
            m_section = Section::Top;
            return;
        }

        EffectParameter param;
        param.isInt = match.captured(1) == QLatin1String("int");
        param.name = match.captured(2);

        const PendingParam pending = m_pendingParam;
        m_pendingParam = PendingParam();
        m_section = Section::Top;

        if (pending.line == 0) {
            error(lineNo, QStringLiteral("参数声明前缺少 //!PARAMETER"));
            return;
        }
        if (!pending.hasDefault) {
            error(pending.line, QStringLiteral("参数 %1 缺少 //!DEFAULT").arg(param.name));
        }
        if (!pending.hasMin) {
            error(pending.line, QStringLiteral("参数 %1 缺少 //!MIN").arg(param.name));
        }
        if (!pending.hasMax) {
            error(pending.line, QStringLiteral("参数 %1 缺少 //!MAX").arg(param.name));
        }
        if (!pending.hasStep) {
            error(pending.line, QStringLiteral("参数 %1 缺少 //!STEP").arg(param.name));
        }
        if (pending.hasMin && pending.hasMax && pending.min > pending.max) {
            error(pending.line, QStringLiteral("参数 %1 的 //!MIN 大于 //!MAX").arg(param.name));
        }
        if (pending.hasDefault && pending.hasMin && pending.hasMax
            && (pending.def < pending.min || pending.def > pending.max)) {
            error(pending.line,
                  QStringLiteral("参数 %1 的默认值 %2 不在 [%3, %4] 内")
                      .arg(param.name)
                      .arg(pending.def)
                      .arg(pending.min)
                      .arg(pending.max));
        }
        if (m_desc.parameter(param.name)) {
            error(lineNo, QStringLiteral("参数 %1 重复声明").arg(param.name));
        }

        param.label = pending.label.isEmpty() ? param.name : pending.label;
        param.def = pending.def;
        param.min = pending.min;
        param.max = pending.max;
        param.step = pending.step;
        m_desc.params.append(param);
    }

    void finalizeTexture(const QString& line, int lineNo)
    {
        static const QRegularExpression pattern(
            QStringLiteral("^Texture2D\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*;"));
        const QRegularExpressionMatch match = pattern.match(line.trimmed());
        if (!match.hasMatch()) {
            error(lineNo, QStringLiteral("纹理声明必须是 Texture2D 变量（例如 Texture2D tmp;）"));
            m_section = Section::Top;
            return;
        }

        EffectTexture texture;
        texture.name = match.captured(1);
        texture.isInput = texture.name == QLatin1String("INPUT");
        texture.isOutput = texture.name == QLatin1String("OUTPUT");
        texture.widthExpr = m_pendingTexture.width;
        texture.heightExpr = m_pendingTexture.height;
        texture.format = m_pendingTexture.format;
        texture.sourceFile = m_pendingTexture.source;
        texture.hasSize = !texture.widthExpr.isEmpty() || !texture.heightExpr.isEmpty();

        const PendingTexture pending = m_pendingTexture;
        m_pendingTexture = PendingTexture();
        m_section = Section::Top;

        if (texture.isInput && (texture.hasSize || !texture.format.isEmpty() || !texture.sourceFile.isEmpty())) {
            error(pending.line, QStringLiteral("INPUT 不能带任何指令"));
        }
        if (texture.hasSize && (texture.widthExpr.isEmpty() || texture.heightExpr.isEmpty())) {
            error(pending.line,
                  QStringLiteral("纹理 %1 的 //!WIDTH 与 //!HEIGHT 必须同时给出").arg(texture.name));
        }
        if (!texture.format.isEmpty() && !isSupportedFormat(texture.format)) {
            error(pending.line,
                  QStringLiteral("纹理 %1 的 FORMAT '%2' 不受支持").arg(texture.name, texture.format));
        }
        if (!texture.isInput && !texture.isOutput && texture.format.isEmpty()
            && texture.sourceFile.isEmpty()) {
            error(pending.line, QStringLiteral("中间纹理 %1 缺少 //!FORMAT").arg(texture.name));
        }
        if (texture.isOutput && !texture.sourceFile.isEmpty()) {
            error(pending.line, QStringLiteral("OUTPUT 不能使用 //!SOURCE"));
        }

        const QString expressions[2] = {texture.widthExpr, texture.heightExpr};
        for (const QString& expression : expressions) {
            if (expression.isEmpty()) {
                continue;
            }
            std::string expressionError;
            const Expr parsed = Expr::parse(expression.toStdString(), &expressionError);
            if (!parsed.valid()) {
                error(pending.line,
                      QStringLiteral("纹理 %1 的尺寸表达式 '%2' 无效：%3")
                          .arg(texture.name, expression, QString::fromStdString(expressionError)));
            }
        }

        if (m_desc.texture(texture.name)) {
            error(lineNo, QStringLiteral("纹理 %1 重复声明").arg(texture.name));
        }

        m_textureLines.insert(texture.name, lineNo);
        m_desc.textures.append(texture);
    }

    void finalizeSampler(const QString& line, int lineNo)
    {
        static const QRegularExpression pattern(
            QStringLiteral("^SamplerState\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*;"));
        const QRegularExpressionMatch match = pattern.match(line.trimmed());
        if (!match.hasMatch()) {
            error(lineNo, QStringLiteral("采样器声明必须是 SamplerState 变量（例如 SamplerState sam;）"));
            m_section = Section::Top;
            return;
        }

        EffectSampler sampler;
        sampler.name = match.captured(1);
        sampler.filter = m_pendingSampler.filter.trimmed().toUpper();
        sampler.address = m_pendingSampler.address.trimmed().toUpper();
        sampler.texture = m_pendingSampler.texture.trimmed();

        const PendingSampler pending = m_pendingSampler;
        m_pendingSampler = PendingSampler();
        m_section = Section::Top;

        if (sampler.filter.isEmpty()) {
            error(pending.line, QStringLiteral("采样器 %1 缺少 //!FILTER").arg(sampler.name));
        } else if (sampler.filter != QLatin1String("LINEAR") && sampler.filter != QLatin1String("POINT")) {
            error(pending.line,
                  QStringLiteral("采样器 %1 的 //!FILTER 只能是 LINEAR 或 POINT").arg(sampler.name));
        }
        if (sampler.address.isEmpty()) {
            sampler.address = QStringLiteral("CLAMP");
        } else if (sampler.address != QLatin1String("CLAMP") && sampler.address != QLatin1String("WRAP")) {
            error(pending.line,
                  QStringLiteral("采样器 %1 的 //!ADDRESS 只能是 CLAMP 或 WRAP").arg(sampler.name));
        }
        if (sampler.texture.isEmpty()) {
            error(pending.line, QStringLiteral("采样器 %1 缺少 //!TEXTURE（本方言必需）").arg(sampler.name));
        }

        for (const EffectSampler& existing : m_desc.samplers) {
            if (existing.name == sampler.name) {
                error(lineNo, QStringLiteral("采样器 %1 重复声明").arg(sampler.name));
            }
        }

        m_desc.samplers.append(sampler);
    }

    void finalizePass(int endLine)
    {
        Q_UNUSED(endLine);
        EffectPass pass = m_currentPass;
        while (!m_passLines.isEmpty() && m_passLines.last().trimmed().isEmpty()) {
            m_passLines.removeLast();
        }
        pass.body = m_passLines.join(QLatin1Char('\n'));
        pass.bodyLine = m_passBodyStartLine;

        m_passLines.clear();
        m_passBodyStarted = false;
        m_currentPass = EffectPass();

        if (pass.index <= 0) {
            return;
        }

        if (pass.in.isEmpty()) {
            error(m_passStartLine, QStringLiteral("通道 %1 缺少 //!IN").arg(pass.index));
        }
        if (pass.out.isEmpty()) {
            error(m_passStartLine, QStringLiteral("通道 %1 缺少 //!OUT").arg(pass.index));
        }
        if (pass.style == QLatin1String("CS")) {
            if (pass.blockX <= 0 || pass.blockY <= 0) {
                error(m_passStartLine, QStringLiteral("通道 %1 缺少 //!BLOCK_SIZE（CS 必需）").arg(pass.index));
            }
            if (pass.threadsX <= 0 || pass.threadsY <= 0 || pass.threadsZ <= 0) {
                error(m_passStartLine, QStringLiteral("通道 %1 缺少 //!NUM_THREADS（CS 必需）").arg(pass.index));
            }
        }

        // 入口函数必须叫 Pass<index>：正文里可能先出现辅助函数（如 FSR 的 FsrEasuTapF），
        // 早期实现取"正文里第一个 void/MF4 函数"会误认。返回值类型同时接受 HLSL 别名与 GLSL 写法。
        static const QRegularExpression entryPattern(
            QStringLiteral("\\b(void|MF4|vec4|float4)\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*\\("));
        const QString wantName = QStringLiteral("Pass%1").arg(pass.index);
        QString entryName;
        auto matches = entryPattern.globalMatch(pass.body);
        while (matches.hasNext()) {
            const QRegularExpressionMatch m = matches.next();
            if (m.captured(2).compare(wantName, Qt::CaseInsensitive) == 0) {
                entryName = m.captured(2);
                break;
            }
        }
        if (entryName.isEmpty()) {
            error(pass.bodyLine > 0 ? pass.bodyLine : m_passStartLine,
                  QStringLiteral("通道 %1 找不到入口函数 %2（CS: void %2(uint2 blockStart, uint3 threadId)，"
                                 "PS: MF4/vec4 %2(float2 pos)）")
                      .arg(pass.index)
                      .arg(wantName));
        } else {
            pass.entryName = entryName;
        }

        if (pass.style == QLatin1String("PS")) {
            pass.blockX = 16;
            pass.blockY = 16;
            pass.threadsX = 16;
            pass.threadsY = 16;
            pass.threadsZ = 1;
        }

        m_desc.passes.append(pass);
    }

    void validateAll()
    {
        if (!m_sawMagic) {
            error(1, QStringLiteral("缺少 //!MAGPIE EFFECT"));
        }
        if (!m_sawVersion) {
            error(m_sawMagic ? m_magicLine : 1, QStringLiteral("缺少 //!VERSION 1"));
        }

        const EffectTexture* input = m_desc.texture(QStringLiteral("INPUT"));
        const EffectTexture* output = m_desc.texture(QStringLiteral("OUTPUT"));
        if (!input) {
            error(1, QStringLiteral("缺少 INPUT 纹理声明"));
        }
        if (!output) {
            error(1, QStringLiteral("缺少 OUTPUT 纹理声明"));
        }
        m_desc.canScale = output ? !output->hasSize : true;

        for (const EffectSampler& sampler : m_desc.samplers) {
            if (!sampler.texture.isEmpty() && !m_desc.texture(sampler.texture)) {
                error(1, QStringLiteral("采样器 %1 绑定了未声明的纹理 %2")
                            .arg(sampler.name, sampler.texture));
            }
        }

        if (m_headerOnly) {
            return;
        }

        if (m_desc.passes.isEmpty()) {
            error(1, QStringLiteral("效果没有任何通道（//!PASS）"));
            return;
        }

        QSet<QString> produced;
        for (int i = 0; i < m_desc.passes.size(); ++i) {
            const EffectPass& pass = m_desc.passes.at(i);
            const bool isLast = i == m_desc.passes.size() - 1;

            for (const QString& name : pass.in) {
                const EffectTexture* texture = m_desc.texture(name);
                if (!texture) {
                    error(pass.bodyLine, QStringLiteral("通道 %1 的 //!IN 引用了未声明的纹理 %2")
                                             .arg(pass.index)
                                             .arg(name));
                    continue;
                }
                if (texture->isOutput) {
                    error(pass.bodyLine, QStringLiteral("通道 %1 的 //!IN 不能使用 OUTPUT").arg(pass.index));
                }
            }

            for (const QString& name : pass.out) {
                const EffectTexture* texture = m_desc.texture(name);
                if (!texture) {
                    error(pass.bodyLine, QStringLiteral("通道 %1 的 //!OUT 引用了未声明的纹理 %2")
                                             .arg(pass.index)
                                             .arg(name));
                    continue;
                }
                if (texture->isInput) {
                    error(pass.bodyLine, QStringLiteral("通道 %1 的 //!OUT 不能写 INPUT").arg(pass.index));
                }
                if (!texture->sourceFile.isEmpty()) {
                    error(pass.bodyLine, QStringLiteral("通道 %1 的 //!OUT 不能写来自文件的纹理 %2")
                                             .arg(pass.index)
                                             .arg(name));
                }
                produced.insert(name);
            }

            const bool hasOutput = pass.out.contains(QStringLiteral("OUTPUT"));
            if (isLast) {
                if (pass.out.size() != 1 || !hasOutput) {
                    error(pass.bodyLine, QStringLiteral("最后一个通道 %1 必须且只能 //!OUT OUTPUT").arg(pass.index));
                }
            } else if (hasOutput) {
                error(pass.bodyLine, QStringLiteral("通道 %1 不是最后一个通道，不能写 OUTPUT").arg(pass.index));
            }
        }

        for (const EffectTexture& texture : m_desc.textures) {
            if (texture.isInput || texture.isOutput || !texture.sourceFile.isEmpty()) {
                continue;
            }
            if (!produced.contains(texture.name)) {
                error(m_textureLines.value(texture.name, 1),
                      QStringLiteral("中间纹理 %1 没有被任何通道输出").arg(texture.name));
            }
        }
    }

    QString m_file;
    bool m_headerOnly = false;
    QStringList m_lines;
    ParseResult m_result;
    EffectDesc m_desc;

    Section m_section = Section::Top;
    int m_sectionLine = 0;
    bool m_stopped = false;

    bool m_sawMagic = false;
    bool m_sawVersion = false;
    int m_magicLine = 0;
    int m_versionLine = 0;

    PendingParam m_pendingParam;
    PendingTexture m_pendingTexture;
    PendingSampler m_pendingSampler;

    EffectPass m_currentPass;
    QStringList m_passLines;
    int m_passStartLine = 0;
    int m_passBodyStartLine = 0;
    bool m_passBodyStarted = false;

    QStringList m_commonLines;
    int m_commonStartLine = 0;
    QHash<QString, int> m_textureLines;
};

} // namespace

QString ParseError::toString() const
{
    return QStringLiteral("%1:%2: %3").arg(file, QString::number(line), message);
}

QString ParseResult::toString() const
{
    QStringList parts;
    for (const ParseError& e : errors) {
        parts.append(e.toString());
    }
    return parts.join(QLatin1Char('\n'));
}

ParseResult parseEffectText(const QString& text, const QString& sourcePath, EffectDesc* out)
{
    Parser parser(text, sourcePath, false);
    return parser.run(out);
}

ParseResult parseHeaderOnly(const QString& text, const QString& sourcePath, EffectDesc* out)
{
    Parser parser(text, sourcePath, true);
    return parser.run(out);
}

QString hashSource(const QString& text)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex());
}

QString builtinEffectsDir()
{
#ifdef WSCALING_BUILTIN_EFFECTS_DIR
    const QString compiled = QString::fromUtf8(WSCALING_BUILTIN_EFFECTS_DIR);
    if (QDir(compiled).exists()) {
        return QDir(compiled).absolutePath();
    }
#endif
    const QByteArray env = qgetenv("WSCALING_EFFECTS_DIR");
    if (!env.isEmpty()) {
        return QDir(QString::fromLocal8Bit(env)).absolutePath();
    }
    QStringList starts;
    if (QCoreApplication::instance()) {
        starts.append(QCoreApplication::applicationDirPath());
    }
    starts.append(QDir::currentPath());
    for (const QString& start : starts) {
        QDir dir(start);
        for (int level = 0; level < 8; ++level) {
            const QString candidate = dir.filePath(QStringLiteral("effects"));
            if (QDir(candidate).exists()) {
                return QDir(candidate).absolutePath();
            }
            if (!dir.cdUp()) {
                break;
            }
        }
    }
    return QString();
}

QString userEffectsDir()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty()) {
        return QString();
    }
    return QDir(base).filePath(QStringLiteral("windowScaling/effects"));
}

QString effectNameForPath(const QString& rootDir, const QString& filePath)
{
    QString relative = QDir(rootDir).relativeFilePath(filePath);
    relative.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (relative.endsWith(QLatin1String(".glsl"), Qt::CaseInsensitive)) {
        relative.chop(5);
    }
    return relative;
}

QVector<EffectEntry> scanDirectory(const QString& rootDir)
{
    QVector<EffectEntry> entries;
    const QDir root(rootDir);
    if (!root.exists()) {
        return entries;
    }

    QDirIterator it(rootDir, QStringList{QStringLiteral("*.glsl")}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            continue;
        }
        const QString text = QString::fromUtf8(file.readAll());

        EffectEntry entry;
        entry.path = QFileInfo(path).absoluteFilePath();
        entry.name = effectNameForPath(root.absolutePath(), entry.path);
        entry.desc.name = entry.name;
        const ParseResult result = parseHeaderOnly(text, entry.path, &entry.desc);
        entry.headerOk = result.ok;

        for (const QString& line : text.split(QLatin1Char('\n'))) {
            if (line.trimmed().startsWith(QLatin1String("//!PASS"))) {
                ++entry.passCount;
            }
        }
        entries.append(entry);
    }

    std::sort(entries.begin(), entries.end());
    return entries;
}

bool EffectEntry::operator<(const EffectEntry& other) const
{
    const QString left = desc.sortName.isEmpty() ? name : desc.sortName;
    const QString right = other.desc.sortName.isEmpty() ? other.name : other.desc.sortName;
    const int compare = QString::compare(left, right, Qt::CaseInsensitive);
    if (compare != 0) {
        return compare < 0;
    }
    return QString::compare(name, other.name, Qt::CaseInsensitive) < 0;
}

QVector<EffectEntry> scanDirectories(const QStringList& roots)
{
    QHash<QString, EffectEntry> byName;
    for (const QString& root : roots) {
        if (root.isEmpty()) {
            continue;
        }
        for (const EffectEntry& entry : scanDirectory(root)) {
            byName.insert(entry.name, entry); // 后面的目录覆盖前面的同名效果
        }
    }

    QVector<EffectEntry> entries;
    entries.reserve(byName.size());
    for (const EffectEntry& entry : byName) {
        entries.append(entry);
    }
    std::sort(entries.begin(), entries.end());
    return entries;
}

QVector<EffectEntry> scanDefaultDirectories()
{
    QStringList roots;
    roots.append(builtinEffectsDir());
    roots.append(userEffectsDir());
    return scanDirectories(roots);
}

const EffectEntry* findEffect(const QVector<EffectEntry>& catalog, const QString& name)
{
    for (const EffectEntry& entry : catalog) {
        if (entry.name == name) {
            return &entry;
        }
    }
    for (const EffectEntry& entry : catalog) {
        if (entry.name.compare(name, Qt::CaseInsensitive) == 0) {
            return &entry;
        }
    }
    return nullptr;
}

bool loadEffect(const EffectEntry& entry, EffectDesc* out, ParseResult* result)
{
    QFile file(entry.path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        ParseResult failed;
        ParseError error;
        error.line = 0;
        error.file = entry.path;
        error.message = QStringLiteral("无法读取效果文件");
        failed.errors.append(error);
        if (result) {
            *result = failed;
        }
        return false;
    }

    EffectDesc desc;
    const ParseResult parsed = parseEffectText(QString::fromUtf8(file.readAll()), entry.path, &desc);
    desc.name = entry.name;
    if (out) {
        *out = desc;
    }
    if (result) {
        *result = parsed;
    }
    return parsed.ok;
}

} // namespace magpiefx
