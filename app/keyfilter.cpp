#include "keyfilter.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QWindow>

#include "core/layout.h"

bool KeyFilter::eventFilter(QObject* target, QEvent* event) {
    const auto type = event->type();
    if ((type != QEvent::KeyPress && type != QEvent::ShortcutOverride) || !target->isWindowType()) return false;
    auto* e = static_cast<QKeyEvent*>(event);
    if (!(e->modifiers() & Qt::ControlModifier) || e->key() < 0x400 || e->key() > 0x4ff) return false;
    const QChar latin = core::latinKey(QChar(char16_t(e->key())));
    if (latin.unicode() >= 0x400) return false;
    QKeyEvent same(type, latin.toUpper().unicode(), e->modifiers(), e->nativeScanCode(), e->nativeVirtualKey(),
                   e->nativeModifiers(), e->text(), e->isAutoRepeat(), quint16(e->count()), e->device());
    same.setTimestamp(e->timestamp());
    same.setAccepted(e->isAccepted());
    QCoreApplication::sendEvent(target, &same);
    e->setAccepted(same.isAccepted());
    return true;
}
