#include "pages.h"

#include "ui_strings.h"
#include "widgets.h"

#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

namespace ws::ui {
namespace {

const char* kScalingTypes[] = {"Fit", "Fill", "Normal", "Absolute"};
const char* kScalingLabels[] = {"modes.fit", "modes.fill", "modes.factor", "modes.absolute"};
const char* kScalingDescs[] = {"modes.fit.desc", "modes.fill.desc", "modes.factor.desc",
                               "modes.absolute.desc"};

const int kScalingTypeCount = 4;

const int kModesListWidth = 320;
//! 描述换行用的文本宽度（略小于实际可用宽度 -> 行高只会偏大，不会压掉一行）。
const int kModeDescriptionWidth = 272;

//! 列表项内容：第一行名称（附默认标记），第二行灰色小字描述（描述为空则只有名称）。
QWidget* makeModeItem(const ws::settings::ScalingMode& mode, bool isDefault, QWidget* parent,
                      int* heightOut)
{
    auto* host = new QWidget(parent);
    // 点击穿到 viewport：列表项选择/键盘导航照旧，item widget 只负责画字。
    host->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* column = new QVBoxLayout(host);
    column->setContentsMargins(8, 5, 8, 5);
    column->setSpacing(1);

    const QString title =
        isDefault ? QStringLiteral("%1  %2").arg(mode.name, text("modes.defaultBadge")) : mode.name;
    auto* name = new QLabel(title, host);
    column->addWidget(name);

    int height = QFontMetrics(name->font()).height();
    if (!mode.description.isEmpty()) {
        QLabel* description = secondaryLabel(mode.description, host);
        QFont font = description->font();
        const qreal size = font.pointSizeF();
        if (size > 1.5) {
            font.setPointSizeF(size - 1.0);
        }
        description->setFont(font);
        description->setWordWrap(true);
        column->addWidget(description);
        height += 1
                  + QFontMetrics(font)
                        .boundingRect(QRect(0, 0, kModeDescriptionWidth, 10000),
                                      Qt::TextWordWrap, mode.description)
                        .height();
    }
    height += 10; // 上下内容边距
    host->setFixedHeight(height);
    if (heightOut) {
        *heightOut = height;
    }
    return host;
}

int scalingTypeIndex(const QString& type)
{
    for (int i = 0; i < kScalingTypeCount; ++i) {
        if (type.compare(QLatin1String(kScalingTypes[i]), Qt::CaseInsensitive) == 0
            || (type.compare(QLatin1String("Factor"), Qt::CaseInsensitive) == 0 && i == 2)) {
            return i;
        }
    }
    return 0;
}

QString scalingTypeAt(int index)
{
    const int clamped = qBound(0, index, kScalingTypeCount - 1);
    return QString::fromLatin1(kScalingTypes[clamped]);
}

QString scaleSummary(const ws::settings::EffectEntry& entry)
{
    const int index = scalingTypeIndex(entry.scalingType);
    if (index == 1) {
        return text(kScalingLabels[index]);
    }
    if (index == 3) {
        return QStringLiteral("%1  %2 x %3 px")
            .arg(text(kScalingLabels[index]))
            .arg(int(entry.scale.width()))
            .arg(int(entry.scale.height()));
    }
    return QStringLiteral("%1  %2x%3")
        .arg(text(kScalingLabels[index]))
        .arg(double(entry.scale.width()), 0, 'g', 3)
        .arg(double(entry.scale.height()), 0, 'g', 3);
}

//! 缩放设置（对应 Magpie 的 ScaleFlyout）。
class ScaleDialog : public QDialog {
public:
    ScaleDialog(const QString& effectName, ws::settings::EffectEntry* entry, QWidget* parent)
        : QDialog(parent)
        , m_entry(entry)
    {
        setWindowTitle(effectName);
        setModal(true);
        setMinimumWidth(380);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 16);
        layout->setSpacing(12);

        auto* form = new QFormLayout();
        form->setLabelAlignment(Qt::AlignLeft);
        form->setSpacing(10);

        m_type = new QComboBox(this);
        for (int i = 0; i < kScalingTypeCount; ++i) {
            m_type->addItem(text(kScalingLabels[i]));
        }
        m_type->setCurrentIndex(scalingTypeIndex(entry->scalingType));
        form->addRow(text("modes.scale.type"), m_type);

        m_factorWidth = new QDoubleSpinBox(this);
        m_factorWidth->setRange(0.05, 16.0);
        m_factorWidth->setSingleStep(0.05);
        m_factorWidth->setDecimals(3);
        m_factorWidth->setValue(entry->scale.width());
        form->addRow(text("modes.widthFactor"), m_factorWidth);

        m_factorHeight = new QDoubleSpinBox(this);
        m_factorHeight->setRange(0.05, 16.0);
        m_factorHeight->setSingleStep(0.05);
        m_factorHeight->setDecimals(3);
        m_factorHeight->setValue(entry->scale.height());
        form->addRow(text("modes.heightFactor"), m_factorHeight);

        m_pixelWidth = new QSpinBox(this);
        m_pixelWidth->setRange(16, 16384);
        m_pixelWidth->setSingleStep(16);
        m_pixelWidth->setValue(int(entry->scale.width()));
        form->addRow(text("modes.widthPixels"), m_pixelWidth);

        m_pixelHeight = new QSpinBox(this);
        m_pixelHeight->setRange(16, 16384);
        m_pixelHeight->setSingleStep(16);
        m_pixelHeight->setValue(int(entry->scale.height()));
        form->addRow(text("modes.heightPixels"), m_pixelHeight);

        layout->addLayout(form);

        m_description = secondaryLabel(text(kScalingDescs[m_type->currentIndex()]), this);
        m_description->setWordWrap(true);
        layout->addWidget(m_description);

        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons->button(QDialogButtonBox::Ok)->setText(text("ok"));
        buttons->button(QDialogButtonBox::Cancel)->setText(text("cancel"));
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);

        connect(m_type, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int index) { updateVisibility(index); });
        updateVisibility(m_type->currentIndex());
    }

protected:
    void accept() override
    {
        const int index = m_type->currentIndex();
        m_entry->scalingType = scalingTypeAt(index);
        if (index == 3) {
            m_entry->scale = QSizeF(m_pixelWidth->value(), m_pixelHeight->value());
        } else if (index != 1) {
            m_entry->scale = QSizeF(m_factorWidth->value(), m_factorHeight->value());
        }
        QDialog::accept();
    }

private:
    void updateVisibility(int index)
    {
        const bool factor = index == 0 || index == 2;
        const bool pixels = index == 3;
        m_factorWidth->setVisible(factor);
        m_factorHeight->setVisible(factor);
        m_pixelWidth->setVisible(pixels);
        m_pixelHeight->setVisible(pixels);
        m_description->setText(text(kScalingDescs[qBound(0, index, kScalingTypeCount - 1)]));
    }

    ws::settings::EffectEntry* m_entry = nullptr;
    QComboBox* m_type = nullptr;
    QDoubleSpinBox* m_factorWidth = nullptr;
    QDoubleSpinBox* m_factorHeight = nullptr;
    QSpinBox* m_pixelWidth = nullptr;
    QSpinBox* m_pixelHeight = nullptr;
    QLabel* m_description = nullptr;
};

//! 参数对话框：按 EffectDesc::params 自动生成控件。
class ParamDialog : public QDialog {
public:
    ParamDialog(const QString& effectName, const magpiefx::EffectDesc& desc,
                ws::settings::EffectEntry* entry, QWidget* parent)
        : QDialog(parent)
        , m_entry(entry)
    {
        setWindowTitle(QStringLiteral("%1 - %2").arg(effectName, text("modes.params")));
        setModal(true);
        setMinimumWidth(420);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 16);
        layout->setSpacing(12);

        auto* content = new QWidget(this);
        auto* form = new QFormLayout(content);
        form->setLabelAlignment(Qt::AlignLeft);
        form->setSpacing(10);

        if (desc.params.isEmpty()) {
            form->addRow(secondaryLabel(text("modes.noParams"), content));
        }
        for (const magpiefx::EffectParameter& parameter : desc.params) {
            const double value = entry->params.value(parameter.name, parameter.def);
            Row row;
            row.name = parameter.name;
            const bool boolean = parameter.isInt && parameter.min == 0.0
                                 && parameter.max == 1.0 && parameter.step == 1.0;
            row.boolean = boolean;
            row.min = parameter.min;
            row.max = parameter.max;

            if (boolean) {
                auto* toggle = makeSwitch(value >= 0.5, nullptr);
                row.toggle = toggle;
                form->addRow(parameter.label, toggle);
            } else if (parameter.isInt) {
                auto* slider = new QSlider(Qt::Horizontal, content);
                slider->setRange(int(parameter.min), int(parameter.max));
                slider->setSingleStep(qMax(1, int(parameter.step > 0 ? parameter.step : 1)));
                slider->setValue(int(value));
                auto* spin = new QSpinBox(content);
                spin->setRange(int(parameter.min), int(parameter.max));
                spin->setValue(int(value));
                connect(slider, &QSlider::valueChanged, spin, &QSpinBox::setValue);
                connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), slider,
                        &QSlider::setValue);
                row.sliderInt = slider;
                row.spinInt = spin;
                form->addRow(parameter.label, rowOf({slider, spin}));
            } else {
                auto* slider = new QSlider(Qt::Horizontal, content);
                slider->setRange(0, 1000);
                const double span = parameter.max > parameter.min ? parameter.max - parameter.min : 1.0;
                slider->setValue(int(qBound(0.0, (value - parameter.min) / span, 1.0) * 1000.0));
                auto* spin = new QDoubleSpinBox(content);
                spin->setDecimals(3);
                spin->setRange(parameter.min, parameter.max);
                spin->setSingleStep(parameter.step > 0 ? parameter.step : span / 100.0);
                spin->setValue(value);
                connect(slider, &QSlider::valueChanged, spin, [spin, parameter, span](int position) {
                    spin->setValue(parameter.min + span * (double(position) / 1000.0));
                });
                connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), slider,
                        [slider, parameter, span](double now) {
                            slider->setValue(
                                int(qBound(0.0, (now - parameter.min) / span, 1.0) * 1000.0));
                        });
                row.sliderFloat = slider;
                row.spinFloat = spin;
                form->addRow(parameter.label, rowOf({slider, spin}));
            }
            m_rows.append(row);
        }

        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(content);
        layout->addWidget(scroll, 1);

        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons->button(QDialogButtonBox::Ok)->setText(text("ok"));
        buttons->button(QDialogButtonBox::Cancel)->setText(text("cancel"));
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
    }

protected:
    void accept() override
    {
        for (const Row& row : m_rows) {
            double value = 0.0;
            if (row.boolean) {
                value = row.toggle->isChecked() ? 1.0 : 0.0;
            } else if (row.sliderInt) {
                value = row.spinInt->value();
            } else {
                value = row.spinFloat->value();
            }
            m_entry->params.insert(row.name, value);
        }
        QDialog::accept();
    }

private:
    struct Row {
        QString name;
        bool boolean = false;
        double min = 0.0;
        double max = 0.0;
        SwitchButton* toggle = nullptr;
        QSlider* sliderInt = nullptr;
        QSpinBox* spinInt = nullptr;
        QSlider* sliderFloat = nullptr;
        QDoubleSpinBox* spinFloat = nullptr;
    };

    ws::settings::EffectEntry* m_entry = nullptr;
    QVector<Row> m_rows;
};

//! 新建 / 重命名：名称 + 可选描述（新建时另有「复制自」）。
class ModeDialog : public QDialog {
public:
    ModeDialog(const QString& title, const QString& name, const QString& description,
               const QStringList* sources, QWidget* parent)
        : QDialog(parent)
    {
        setWindowTitle(title);
        setModal(true);
        setMinimumWidth(360);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 16);
        layout->setSpacing(10);

        auto* form = new QFormLayout();
        form->setLabelAlignment(Qt::AlignLeft);
        m_name = new QLineEdit(name, this);
        m_name->setPlaceholderText(text("modes.name"));
        form->addRow(text("modes.name"), m_name);
        m_description = new QLineEdit(description, this);
        m_description->setPlaceholderText(text("modes.description.ph"));
        form->addRow(text("modes.description"), m_description);
        if (sources) {
            m_source = new QComboBox(this);
            m_source->addItem(text("none"));
            m_source->addItems(*sources);
            form->addRow(text("modes.copyFrom"), m_source);
        }
        layout->addLayout(form);

        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons->button(QDialogButtonBox::Ok)->setText(text("ok"));
        buttons->button(QDialogButtonBox::Cancel)->setText(text("cancel"));
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
        m_name->setFocus();
    }

    QString name() const { return m_name->text().trimmed(); }
    QString description() const { return m_description->text().trimmed(); }
    int sourceIndex() const { return m_source ? m_source->currentIndex() - 1 : -1; }

private:
    QLineEdit* m_name = nullptr;
    QLineEdit* m_description = nullptr;
    QComboBox* m_source = nullptr;
};

} // namespace

ScalingModesPage::ScalingModesPage(ws::settings::AppSettings* settings,
                                   const EffectCatalog* catalog, QWidget* parent)
    : QWidget(parent)
    , m_settings(settings)
    , m_catalog(catalog)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* frame = new PageFrame(text("modes.title"), this);
    root->addWidget(frame);

    auto* split = new QWidget(frame);
    auto* splitLayout = new QHBoxLayout(split);
    splitLayout->setContentsMargins(0, 0, 0, 0);
    splitLayout->setSpacing(18);

    auto* left = new QWidget(split);
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(8);

    m_modes = new QListWidget(left);
    m_modes->setFixedWidth(kModesListWidth);
    m_modes->setMinimumHeight(320);
    leftLayout->addWidget(m_modes, 1);

    auto* createButton = new QPushButton(text("create"), left);
    auto* renameButton = new QPushButton(text("rename"), left);
    auto* deleteButton = new QPushButton(text("delete"), left);
    auto* buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(4);
    buttons->addWidget(createButton);
    buttons->addWidget(renameButton);
    buttons->addWidget(deleteButton);
    buttons->addStretch(1);
    leftLayout->addLayout(buttons);

    // 「覆盖预设」语义：一键把缩放模式列表换回内置社区预设（不动配置档等其它设置）。
    auto* setDefaultButton = new QPushButton(text("modes.setDefault"), left);
    auto* restoreButton = new QPushButton(text("modes.restoreBuiltin"), left);
    leftLayout->addWidget(rowOf({setDefaultButton, restoreButton}));

    auto* exportButton = new QPushButton(text("modes.export"), left);
    auto* importButton = new QPushButton(text("modes.import"), left);
    leftLayout->addWidget(rowOf({exportButton, importButton}));

    auto* right = new QWidget(split);
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(8);

    m_summary = secondaryLabel(QString(), right);
    rightLayout->addWidget(m_summary);

    m_effectHost = new QWidget(right);
    m_effectLayout = new QVBoxLayout(m_effectHost);
    m_effectLayout->setContentsMargins(0, 0, 0, 0);
    m_effectLayout->setSpacing(8);
    rightLayout->addWidget(m_effectHost);

    auto* addButton = new QPushButton(text("modes.addEffect"), right);
    addButton->setMinimumWidth(140);
    rightLayout->addWidget(addButton, 0, Qt::AlignLeft);
    rightLayout->addStretch(1);

    splitLayout->addWidget(left, 0);
    splitLayout->addWidget(right, 1);
    frame->addWidget(split);

    connect(m_modes, &QListWidget::currentRowChanged, this, [this](int) { rebuildEffects(); });
    connect(createButton, &QPushButton::clicked, this, &ScalingModesPage::createMode);
    connect(renameButton, &QPushButton::clicked, this, &ScalingModesPage::renameMode);
    connect(deleteButton, &QPushButton::clicked, this, &ScalingModesPage::deleteMode);
    connect(setDefaultButton, &QPushButton::clicked, this, &ScalingModesPage::setAsDefaultMode);
    connect(restoreButton, &QPushButton::clicked, this, &ScalingModesPage::restoreBuiltinModes);
    connect(exportButton, &QPushButton::clicked, this, &ScalingModesPage::exportModes);
    connect(importButton, &QPushButton::clicked, this, &ScalingModesPage::importModes);
    connect(addButton, &QPushButton::clicked, this, &ScalingModesPage::addEffectFromMenu);

    reloadModes(0);
}

void ScalingModesPage::reload()
{
    reloadModes(m_modes->currentRow());
}

void ScalingModesPage::reloadModes(int keepRow)
{
    m_modes->blockSignals(true);
    m_modes->clear();
    const QString defaultMode =
        !m_settings->profiles.isEmpty() ? m_settings->profiles.at(0).scalingMode : QString();
    for (const ws::settings::ScalingMode& mode : m_settings->scalingModes) {
        auto* item = new QListWidgetItem(m_modes);
        // 名称/描述由 item widget 绘制：DisplayRole 留空，否则 Qt 会在行内再画一遍名称。
        item->setData(Qt::AccessibleTextRole, mode.name);
        item->setData(Qt::UserRole, mode.description);
        int height = 0;
        QWidget* host = makeModeItem(mode, mode.name == defaultMode, m_modes, &height);
        item->setSizeHint(QSize(0, height));
        m_modes->setItemWidget(item, host);
    }
    m_modes->blockSignals(false);
    const int row = qBound(0, keepRow, qMax(0, m_modes->count() - 1));
    if (m_modes->count() > 0) {
        m_modes->setCurrentRow(row);
    }
    rebuildEffects();
}

void ScalingModesPage::rebuildEffects()
{
    while (QLayoutItem* item = m_effectLayout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }

    const int index = m_modes->currentRow();
    if (index < 0 || index >= m_settings->scalingModes.size()) {
        m_summary->setText(QString());
        return;
    }
    const ws::settings::ScalingMode& mode = m_settings->scalingModes.at(index);
    m_summary->setText(text("modes.effectCount").arg(mode.effects.size()));

    if (mode.effects.isEmpty()) {
        m_effectLayout->addWidget(secondaryLabel(text("modes.empty"), m_effectHost));
        return;
    }

    for (int i = 0; i < mode.effects.size(); ++i) {
        const ws::settings::EffectEntry& entry = mode.effects.at(i);
        auto* scaleButton = new QPushButton(text("modes.scale"));
        auto* paramsButton = new QPushButton(text("modes.params"));
        auto* upButton = new QPushButton(QStringLiteral("\u25B2"));
        auto* downButton = new QPushButton(QStringLiteral("\u25BC"));
        auto* deleteButton = new QPushButton(QStringLiteral("\u2715"));
        upButton->setFixedWidth(30);
        downButton->setFixedWidth(30);
        deleteButton->setFixedWidth(30);
        upButton->setEnabled(i > 0);
        downButton->setEnabled(i + 1 < mode.effects.size());

        auto* card = new SettingsCard(entry.effect, scaleSummary(entry),
                                      rowOf({scaleButton, paramsButton, upButton, downButton,
                                             deleteButton}),
                                      m_effectHost);
        m_effectLayout->addWidget(card);

        connect(scaleButton, &QPushButton::clicked, this, [this, i] { editScale(i); });
        connect(paramsButton, &QPushButton::clicked, this, [this, i] { editParams(i); });
        connect(upButton, &QPushButton::clicked, this, [this, i] { moveEffect(i, -1); });
        connect(downButton, &QPushButton::clicked, this, [this, i] { moveEffect(i, 1); });
        connect(deleteButton, &QPushButton::clicked, this, [this, i] { removeEffect(i); });
    }
}

void ScalingModesPage::addEffectFromMenu()
{
    const int modeIndex = m_modes->currentRow();
    if (modeIndex < 0 || modeIndex >= m_settings->scalingModes.size()) {
        return;
    }

    QMenu menu(this);
    QStringList names;
    for (const EffectGroup& group : m_catalog->groups()) {
        if (group.entries.isEmpty()) {
            continue;
        }
        QMenu* target = group.name.isEmpty() ? &menu : menu.addMenu(group.name);
        for (const magpiefx::EffectEntry& entry : group.entries) {
            QAction* action = target->addAction(entry.name);
            action->setData(entry.name);
            names.append(entry.name);
        }
    }
    if (names.isEmpty()) {
        menu.addAction(text("unknownEffect"))->setEnabled(false);
    }

    QAction* chosen = menu.exec(QCursor::pos());
    if (!chosen || !chosen->data().isValid()) {
        return;
    }
    const QString name = chosen->data().toString();

    ws::settings::EffectEntry entry;
    entry.effect = name;
    entry.scalingType = QStringLiteral("Fit");
    if (const magpiefx::EffectEntry* found = m_catalog->find(name)) {
        for (const magpiefx::EffectParameter& parameter : found->desc.params) {
            entry.params.insert(parameter.name, parameter.def);
        }
    }
    m_settings->scalingModes[modeIndex].effects.append(entry);
    rebuildEffects();
    emit settingsChanged();
}

void ScalingModesPage::editScale(int effectIndex)
{
    const int modeIndex = m_modes->currentRow();
    if (modeIndex < 0 || modeIndex >= m_settings->scalingModes.size()) {
        return;
    }
    auto& effects = m_settings->scalingModes[modeIndex].effects;
    if (effectIndex < 0 || effectIndex >= effects.size()) {
        return;
    }
    ScaleDialog dialog(effects.at(effectIndex).effect, &effects[effectIndex], this);
    if (dialog.exec() == QDialog::Accepted) {
        rebuildEffects();
        emit settingsChanged();
    }
}

void ScalingModesPage::editParams(int effectIndex)
{
    const int modeIndex = m_modes->currentRow();
    if (modeIndex < 0 || modeIndex >= m_settings->scalingModes.size()) {
        return;
    }
    auto& effects = m_settings->scalingModes[modeIndex].effects;
    if (effectIndex < 0 || effectIndex >= effects.size()) {
        return;
    }
    ws::settings::EffectEntry& entry = effects[effectIndex];
    const magpiefx::EffectEntry* found = m_catalog->find(entry.effect);
    if (!found) {
        QMessageBox::information(this, entry.effect,
                                 QStringLiteral("%1：%2").arg(text("modes.effectMissing"),
                                                              entry.effect));
        return;
    }
    ParamDialog dialog(entry.effect, found->desc, &entry, this);
    if (dialog.exec() == QDialog::Accepted) {
        emit settingsChanged();
    }
}

void ScalingModesPage::moveEffect(int effectIndex, int delta)
{
    const int modeIndex = m_modes->currentRow();
    if (modeIndex < 0 || modeIndex >= m_settings->scalingModes.size()) {
        return;
    }
    auto& effects = m_settings->scalingModes[modeIndex].effects;
    const int target = effectIndex + delta;
    if (effectIndex < 0 || effectIndex >= effects.size() || target < 0 || target >= effects.size()) {
        return;
    }
    effects.swapItemsAt(effectIndex, target);
    rebuildEffects();
    emit settingsChanged();
}

void ScalingModesPage::removeEffect(int effectIndex)
{
    const int modeIndex = m_modes->currentRow();
    if (modeIndex < 0 || modeIndex >= m_settings->scalingModes.size()) {
        return;
    }
    auto& effects = m_settings->scalingModes[modeIndex].effects;
    if (effectIndex < 0 || effectIndex >= effects.size()) {
        return;
    }
    effects.remove(effectIndex);
    rebuildEffects();
    emit settingsChanged();
}

void ScalingModesPage::createMode()
{
    const QStringList sources = ws::settings::scalingModeNames(*m_settings);
    ModeDialog dialog(text("modes.new"), QString(), QString(), &sources, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString name = dialog.name();
    if (name.isEmpty()) {
        QMessageBox::warning(this, text("modes.new"), text("msg.needName"));
        return;
    }
    if (sources.contains(name)) {
        QMessageBox::warning(this, text("modes.new"), text("msg.nameTaken"));
        return;
    }
    ws::settings::ScalingMode mode;
    mode.name = name;
    mode.description = dialog.description();
    const int source = dialog.sourceIndex();
    if (source >= 0 && source < m_settings->scalingModes.size()) {
        mode.effects = m_settings->scalingModes.at(source).effects;
    }
    m_settings->scalingModes.append(mode);
    reloadModes(m_settings->scalingModes.size() - 1);
    emit settingsChanged();
}

void ScalingModesPage::renameMode()
{
    const int index = m_modes->currentRow();
    if (index < 0 || index >= m_settings->scalingModes.size()) {
        return;
    }
    const ws::settings::ScalingMode& current = m_settings->scalingModes.at(index);
    ModeDialog dialog(text("rename"), current.name, current.description, nullptr, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString name = dialog.name();
    if (name.isEmpty()) {
        return;
    }
    if (name != m_settings->scalingModes.at(index).name
        && ws::settings::scalingModeNames(*m_settings).contains(name)) {
        QMessageBox::warning(this, text("rename"), text("msg.nameTaken"));
        return;
    }
    const QString previous = m_settings->scalingModes.at(index).name;
    m_settings->scalingModes[index].name = name;
    m_settings->scalingModes[index].description = dialog.description();
    for (ws::settings::Profile& profile : m_settings->profiles) {
        if (profile.scalingMode == previous) {
            profile.scalingMode = name;
        }
    }
    reloadModes(index);
    emit settingsChanged();
}

void ScalingModesPage::deleteMode()
{
    const int index = m_modes->currentRow();
    if (index < 0 || index >= m_settings->scalingModes.size()) {
        return;
    }
    if (m_settings->scalingModes.size() <= 1) {
        QMessageBox::warning(this, text("delete"), text("msg.lastMode"));
        return;
    }
    const QString name = m_settings->scalingModes.at(index).name;
    QStringList linked;
    for (const ws::settings::Profile& profile : m_settings->profiles) {
        if (profile.scalingMode == name) {
            linked.append(profile.name);
        }
    }
    QString body = text("modes.deleteTitle");
    if (!linked.isEmpty()) {
        body += QStringLiteral("\n\n%1\n%2")
                    .arg(text("modes.deleteLinked"), linked.join(QStringLiteral("、")));
    }
    if (QMessageBox::question(this, text("delete"), body) != QMessageBox::Yes) {
        return;
    }
    m_settings->scalingModes.remove(index);
    const QString fallback = m_settings->scalingModes.at(0).name;
    for (ws::settings::Profile& profile : m_settings->profiles) {
        if (profile.scalingMode == name) {
            profile.scalingMode = fallback;
        }
    }
    reloadModes(qMin(index, m_settings->scalingModes.size() - 1));
    emit settingsChanged();
}

void ScalingModesPage::setAsDefaultMode()
{
    const int index = m_modes->currentRow();
    if (index < 0 || index >= m_settings->scalingModes.size()) {
        return;
    }
    const ws::settings::ScalingMode& mode = m_settings->scalingModes.at(index);
    if (!m_settings->profiles.isEmpty()) {
        m_settings->profiles[0].scalingMode = mode.name;
    }
    m_settings->chain = mode.effects;
    reloadModes(index);
    emit settingsChanged();
}

void ScalingModesPage::restoreBuiltinModes()
{
    if (QMessageBox::question(this, text("modes.restoreBuiltin"), text("modes.restoreConfirm"))
        != QMessageBox::Yes) {
        return;
    }
    ws::settings::applyBuiltinScalingModes(m_settings);
    reloadModes(0);
    emit settingsChanged();
    QMessageBox::information(
        this, text("modes.restoreBuiltin"),
        text("modes.restoreDone").arg(m_settings->scalingModes.size()));
}

void ScalingModesPage::exportModes()
{
    const QString path = QFileDialog::getSaveFileName(
        this, text("modes.export"), QStringLiteral("scaling-modes.json"),
        QStringLiteral("JSON (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, text("modes.export"), file.errorString());
        return;
    }
    file.write(QJsonDocument(ws::settings::exportScalingModesJson(m_settings->scalingModes))
                   .toJson(QJsonDocument::Indented));
    file.close();
}

void ScalingModesPage::importModes()
{
    const QString path = QFileDialog::getOpenFileName(
        this, text("modes.import"), QString(), QStringLiteral("JSON (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, text("modes.import"), file.errorString());
        return;
    }
    QVector<ws::settings::ScalingMode> imported;
    QString error;
    if (!ws::settings::importScalingModesJson(file.readAll(), &imported, &error)) {
        QMessageBox::warning(this, text("modes.import"), error);
        return;
    }
    ws::settings::mergeImportedScalingModes(m_settings, imported, true);
    reloadModes(0);
    emit settingsChanged();
    QMessageBox::information(this, text("modes.import"),
                             text("modes.importDone").arg(imported.size()));
}

} // namespace ws::ui
