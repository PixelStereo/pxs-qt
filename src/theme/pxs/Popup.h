#pragma once
// A menu or a dialog that runs an event loop of its own (exec). Anything may happen under it, its parent going included: a panel is made
// again when a device changes. On the stack, it would then be deleted twice. Here the parent takes it along, exec() answers as if it had
// been cancelled, and what follows must not use the parent.
#include <QMessageBox>
#include <QPointer>
#include <QWidget>

namespace pxs {

template <class T> class Popup
{
public:
    explicit Popup(QWidget *parent) : m_popup(new T(parent)) {}
    ~Popup() { delete m_popup.data(); }
    Popup(const Popup &) = delete;
    Popup &operator=(const Popup &) = delete;
    T &operator*() const { return *m_popup; }

private:
    QPointer<T> m_popup;
};

// QMessageBox::question(), whose parent may go while it waits as well: the answer is then no button
inline QMessageBox::StandardButton ask(QWidget *parent, const QString &title, const QString &text,
                                       QMessageBox::StandardButtons buttons = QMessageBox::Yes | QMessageBox::No,
                                       QMessageBox::StandardButton byDefault = QMessageBox::NoButton,
                                       QMessageBox::Icon icon = QMessageBox::Question)
{
    const Popup<QMessageBox> popup(parent);
    QMessageBox &box = *popup;
    box.setIcon(icon);
    box.setWindowTitle(title);
    box.setText(text);
    box.setStandardButtons(buttons);
    box.setDefaultButton(byDefault);
    return QMessageBox::StandardButton(box.exec());
}

// And QMessageBox::information() or warning()
inline void tell(QWidget *parent, const QString &title, const QString &text, QMessageBox::Icon icon = QMessageBox::Information)
{
    ask(parent, title, text, QMessageBox::Ok, QMessageBox::NoButton, icon);
}

} // namespace pxs
