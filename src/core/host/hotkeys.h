#pragma once

#include <QElapsedTimer>
#include <QObject>

struct _XDisplay;

//! F2/F3 的 root 级 XGrabKey（独立 Display 连接，与 Injector 的 Esc/F1 互不干扰）。
class Hotkeys : public QObject {
    Q_OBJECT
public:
    explicit Hotkeys(QObject* parent = nullptr);
    ~Hotkeys() override;

    bool open();
    void close();

    int fd() const;
    bool grabbed() const { return m_grabbed; }
    int lastError() const { return m_error; }

public slots:
    void drain();

signals:
    void modeCycled();     //!< F2
    void scalingToggled(); //!< F3

private:
    _XDisplay* m_dpy = nullptr;
    unsigned long m_root = 0;
    unsigned char m_f2 = 0;
    unsigned char m_f3 = 0;
    bool m_grabbed = false;
    int m_error = 0;
    QElapsedTimer m_guard;
};
