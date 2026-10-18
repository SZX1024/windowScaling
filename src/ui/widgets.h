#pragma once

#include <QAbstractButton>
#include <QFrame>
#include <QString>
#include <QWidget>

#include <functional>
#include <initializer_list>

class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace ws::ui {

//! 开关（自绘胶囊）。QCheckBox 的默认外观与 Magpie 的 ToggleSwitch 差距太大。
class SwitchButton : public QAbstractButton {
    Q_OBJECT
public:
    explicit SwitchButton(QWidget* parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
};

//! 卡片：标题 + 描述 + 右侧控件，圆角 6、1px 边框、hover 变色。
class SettingsCard : public QFrame {
    Q_OBJECT
public:
    explicit SettingsCard(const QString& title, const QString& description = QString(),
                          QWidget* trailing = nullptr, QWidget* parent = nullptr);
    void setTrailing(QWidget* widget);
    void setDescription(const QString& description);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QLabel* m_title = nullptr;
    QLabel* m_description = nullptr;
    QHBoxLayout* m_row = nullptr;
    QWidget* m_trailing = nullptr;
    bool m_hover = false;
};

//! 分组：小标题 + 卡片列表。
class SettingsGroup : public QWidget {
    Q_OBJECT
public:
    explicit SettingsGroup(const QString& title, QWidget* parent = nullptr);
    SettingsCard* addCard(const QString& title, const QString& description = QString(),
                          QWidget* trailing = nullptr);

private:
    QVBoxLayout* m_cards = nullptr;
};

//! 页面框架：28px 标题 + 可滚动内容区。
class PageFrame : public QWidget {
    Q_OBJECT
public:
    explicit PageFrame(const QString& title, QWidget* parent = nullptr);
    void addWidget(QWidget* widget, int stretch = 0);
    QVBoxLayout* bodyLayout() const { return m_body; }

private:
    QVBoxLayout* m_body = nullptr;
    QScrollArea* m_scroll = nullptr;
};

//! 键帽控件：显示当前快捷键，点击进入录制。
class ShortcutControl : public QWidget {
    Q_OBJECT
public:
    explicit ShortcutControl(QWidget* parent = nullptr);
    QString shortcut() const { return m_shortcut; }
    void setShortcut(const QString& shortcut);

signals:
    void shortcutChanged(const QString& shortcut);

private:
    void record();
    void refresh();

    QPushButton* m_keycap = nullptr;
    QString m_shortcut;
};

//! 次要文字（灰）。
QLabel* secondaryLabel(const QString& label, QWidget* parent = nullptr);
//! 下拉框：items 与 current 对应。
QComboBox* makeCombo(const QStringList& items, int currentIndex);
SwitchButton* makeSwitch(bool on, const std::function<void(bool)>& handler);
//! 水平容器（自动居中垂直对齐）。
QWidget* rowOf(std::initializer_list<QWidget*> widgets, int spacing = 8);

} // namespace ws::ui
