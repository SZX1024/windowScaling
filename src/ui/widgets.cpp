#include "widgets.h"

#include "ui_strings.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QEvent>
#include <QPaintEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

#include <cstdio>

namespace ws::ui {
namespace {

bool darkMode(const QWidget* widget)
{
    return widget->palette().color(QPalette::Window).lightness() < 128;
}

QColor blend(const QColor& from, const QColor& to, double ratio)
{
    return QColor::fromRgbF(from.redF() + (to.redF() - from.redF()) * ratio,
                            from.greenF() + (to.greenF() - from.greenF()) * ratio,
                            from.blueF() + (to.blueF() - from.blueF()) * ratio);
}

const char* kKeycapStyle = R"(
QPushButton#keycap {
    border: 1px solid palette(mid);
    border-radius: 4px;
    padding: 4px 10px;
    min-width: 96px;
    font-family: monospace;
    background-color: palette(alternate-base);
}
QPushButton#keycap:hover {
    border-color: palette(highlight);
}
)";

//! 快捷键录制：按下组合即返回，Backspace 清除，Esc 取消。
class ShortcutDialog : public QDialog {
public:
    explicit ShortcutDialog(const QString& current, QWidget* parent)
        : QDialog(parent)
        , m_value(current)
    {
        setWindowTitle(text("msg.pressKeys"));
        setModal(true);
        setMinimumWidth(360);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(20, 18, 20, 18);
        layout->setSpacing(10);

        auto* title = new QLabel(text("msg.pressKeys"), this);
        QFont titleFont = title->font();
        titleFont.setPointSizeF(titleFont.pointSizeF() + 2.0);
        titleFont.setBold(true);
        title->setFont(titleFont);
        layout->addWidget(title);

        auto* hint = secondaryLabel(text("msg.shortcutHint"));
        hint->setWordWrap(true);
        layout->addWidget(hint);
        layout->addStretch(1);
    }

    QString value() const { return m_value; }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        const int key = event->key();
        if (key == Qt::Key_Escape) {
            reject();
            return;
        }
        if (key == Qt::Key_Backspace || key == Qt::Key_Delete) {
            m_value.clear();
            accept();
            return;
        }
        if (key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Shift
            || key == Qt::Key_Meta || key == Qt::Key_AltGr || key == Qt::Key_CapsLock
            || key == Qt::Key_NumLock || key == Qt::Key_unknown || key == 0) {
            return; // 只按住了修饰键，继续等
        }
        int sequence = key;
        const Qt::KeyboardModifiers modifiers = event->modifiers();
        if (modifiers & Qt::ControlModifier) {
            sequence |= Qt::CTRL;
        }
        if (modifiers & Qt::AltModifier) {
            sequence |= Qt::ALT;
        }
        if (modifiers & Qt::ShiftModifier) {
            sequence |= Qt::SHIFT;
        }
        if (modifiers & Qt::MetaModifier) {
            sequence |= Qt::META;
        }
        m_value = QKeySequence(sequence).toString(QKeySequence::PortableText);
        accept();
    }

private:
    QString m_value;
};

} // namespace

// ---------------------------------------------------------------- SwitchButton

SwitchButton::SwitchButton(QWidget* parent)
    : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

QSize SwitchButton::sizeHint() const
{
    return QSize(40, 22);
}

void SwitchButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF track(0.5, 2.5, width() - 1.0, height() - 5.0);
    const QColor accent = palette().color(QPalette::Highlight);
    const QColor idle = blend(palette().color(QPalette::Base), palette().color(QPalette::Mid),
                              darkMode(this) ? 0.55 : 0.65);

    painter.setPen(Qt::NoPen);
    painter.setBrush(isChecked() ? accent : idle);
    painter.drawRoundedRect(track, track.height() / 2.0, track.height() / 2.0);

    const double knob = track.height() - 4.0;
    const double left = isChecked() ? track.right() - knob - 2.0 : track.left() + 2.0;
    painter.setBrush(palette().color(QPalette::Base));
    painter.drawEllipse(QRectF(left, track.top() + 2.0, knob, knob));

    if (hasFocus()) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(accent, 1.0));
        painter.drawRoundedRect(track.adjusted(-1.5, -1.5, 1.5, 1.5), track.height() / 2.0 + 1.5,
                                track.height() / 2.0 + 1.5);
    }
}

// ---------------------------------------------------------------- SettingsCard

SettingsCard::SettingsCard(const QString& title, const QString& description, QWidget* trailing,
                           QWidget* parent)
    : QFrame(parent)
{
    setAttribute(Qt::WA_Hover, true);
    setFrameShape(QFrame::NoFrame);

    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(16, 12, 16, 12);
    m_row->setSpacing(16);

    auto* column = new QVBoxLayout();
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(2);

    m_title = new QLabel(title, this);
    QFont titleFont = m_title->font();
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    column->addWidget(m_title);

    m_description = secondaryLabel(description, this);
    m_description->setWordWrap(true);
    m_description->setVisible(!description.isEmpty());
    column->addWidget(m_description);

    m_row->addLayout(column, 1);
    if (trailing) {
        setTrailing(trailing);
    }
}

void SettingsCard::setTrailing(QWidget* widget)
{
    if (m_trailing) {
        m_row->removeWidget(m_trailing);
        m_trailing->deleteLater();
    }
    m_trailing = widget;
    if (m_trailing) {
        m_trailing->setParent(this);
        m_row->addWidget(m_trailing, 0, Qt::AlignVCenter | Qt::AlignRight);
    }
}

void SettingsCard::setDescription(const QString& description)
{
    m_description->setText(description);
    m_description->setVisible(!description.isEmpty());
}

void SettingsCard::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF box(0.5, 0.5, width() - 1.0, height() - 1.0);
    QColor background = palette().color(QPalette::Base);
    if (m_hover) {
        const QColor target = darkMode(this) ? Qt::white : palette().color(QPalette::WindowText);
        background = blend(background, target, darkMode(this) ? 0.06 : 0.03);
    }
    painter.setBrush(background);
    painter.setPen(QPen(palette().color(QPalette::Mid), 1.0));
    painter.drawRoundedRect(box, 6.0, 6.0);
}

void SettingsCard::enterEvent(QEnterEvent* event)
{
    m_hover = true;
    update();
    QFrame::enterEvent(event);
}

void SettingsCard::leaveEvent(QEvent* event)
{
    m_hover = false;
    update();
    QFrame::leaveEvent(event);
}

// --------------------------------------------------------------- SettingsGroup

SettingsGroup::SettingsGroup(const QString& title, QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    auto* header = secondaryLabel(title, this);
    QFont headerFont = header->font();
    headerFont.setBold(true);
    header->setFont(headerFont);
    layout->addWidget(header);

    m_cards = new QVBoxLayout();
    m_cards->setContentsMargins(0, 0, 0, 0);
    m_cards->setSpacing(8);
    layout->addLayout(m_cards);
}

SettingsCard* SettingsGroup::addCard(const QString& title, const QString& description,
                                     QWidget* trailing)
{
    auto* card = new SettingsCard(title, description, trailing, this);
    m_cards->addWidget(card);
    return card;
}

// ------------------------------------------------------------------ PageFrame

PageFrame::PageFrame(const QString& title, QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(28, 20, 16, 20);
    layout->setSpacing(14);

    auto* heading = new QLabel(title, this);
    QFont headingFont = heading->font();
    headingFont.setPointSizeF(28.0);
    headingFont.setBold(true);
    heading->setFont(headingFont);
    layout->addWidget(heading);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);

    auto* content = new QWidget(m_scroll);
    content->setAutoFillBackground(false);
    m_body = new QVBoxLayout(content);
    m_body->setContentsMargins(0, 0, 12, 0);
    m_body->setSpacing(16);
    m_body->addStretch(1);

    m_scroll->setWidget(content);
    layout->addWidget(m_scroll, 1);
}

void PageFrame::addWidget(QWidget* widget, int stretch)
{
    m_body->insertWidget(m_body->count() - 1, widget, stretch);
}

// ------------------------------------------------------------- ShortcutControl

ShortcutControl::ShortcutControl(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    m_keycap = new QPushButton(this);
    m_keycap->setObjectName(QStringLiteral("keycap"));
    m_keycap->setStyleSheet(QString::fromLatin1(kKeycapStyle));
    m_keycap->setToolTip(text("msg.shortcutHint"));
    m_keycap->setCursor(Qt::PointingHandCursor);
    connect(m_keycap, &QPushButton::clicked, this, &ShortcutControl::record);
    layout->addWidget(m_keycap);

    refresh();
}

void ShortcutControl::setShortcut(const QString& shortcut)
{
    m_shortcut = shortcut;
    refresh();
}

void ShortcutControl::refresh()
{
    m_keycap->setText(m_shortcut.isEmpty() ? text("none") : m_shortcut);
}

void ShortcutControl::record()
{
    ShortcutDialog dialog(m_shortcut, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (m_shortcut == dialog.value()) {
        return;
    }
    m_shortcut = dialog.value();
    refresh();
    emit shortcutChanged(m_shortcut);
}

// -------------------------------------------------------------------- helpers

QLabel* secondaryLabel(const QString& label, QWidget* parent)
{
    auto* widget = new QLabel(label, parent);
    QPalette palette = widget->palette();
    QColor color = palette.color(QPalette::WindowText);
    color.setAlphaF(0.62);
    palette.setColor(QPalette::WindowText, color);
    widget->setPalette(palette);
    return widget;
}

QComboBox* makeCombo(const QStringList& items, int currentIndex)
{
    auto* combo = new QComboBox();
    combo->addItems(items);
    combo->setMinimumWidth(180);
    if (currentIndex >= 0 && currentIndex < items.size()) {
        combo->setCurrentIndex(currentIndex);
    }
    return combo;
}

SwitchButton* makeSwitch(bool on, const std::function<void(bool)>& handler)
{
    auto* button = new SwitchButton();
    button->setChecked(on);
    if (handler) {
        QObject::connect(button, &SwitchButton::toggled, button, handler);
    }
    return button;
}

QWidget* rowOf(std::initializer_list<QWidget*> widgets, int spacing)
{
    auto* container = new QWidget();
    auto* layout = new QHBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing);
    for (QWidget* widget : widgets) {
        if (widget) {
            layout->addWidget(widget, 0, Qt::AlignVCenter);
        }
    }
    layout->addStretch(1);
    return container;
}

} // namespace ws::ui
