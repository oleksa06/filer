// Copy, paste and the like compare the key itself, and with a Cyrillic layout
// that is a Cyrillic letter. Hands such keys over as their Latin neighbours.
#pragma once

#include <QObject>

class KeyFilter : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;
    bool eventFilter(QObject* target, QEvent* event) override;
};
