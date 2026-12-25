#include "textdraft.h"

#include <QTextBlock>
#include <QTextDocument>
#include <QtConcurrent>

#include "core/dirreader.h"

void TextDraft::open(const QByteArray& path) {
    close();
    path_ = path;
    QtConcurrent::run(core::ioPool(), core::readTextFile, path).then(this, [this, serial = serial_](const core::TextFile& f) {
        if (serial != serial_) return;
        if (!f.error.isEmpty()) {
            emit refused(f.error);
            return;
        }
        file_ = f;
        emit opened();
    });
}

void TextDraft::close() {
    ++serial_;
    path_.clear();
    file_ = {};
    document_ = nullptr;
    if (std::exchange(saving_, false)) emit savingChanged();
}

// toPlainText() would turn no-break spaces into plain ones.
QString TextDraft::current() const {
    QString text = document_->textDocument()->toRawText();
    text.replace(QChar::ParagraphSeparator, u'\n');
    return text;
}

bool TextDraft::begin(QQuickTextDocument* document) {
    document_ = document;
    if (current() != file_.text) {
        document_ = nullptr;
        return false;
    }
    document->textDocument()->setModified(false);
    return true;
}

int TextDraft::positionOf(int line, int column) const {
    if (!document_) return 0;
    const QTextBlock block = document_->textDocument()->findBlockByNumber(line);
    return block.isValid() ? block.position() + std::clamp(column, 0, block.length() - 1) : 0;
}

int TextDraft::lineAt(int position) const { return document_ ? std::max(0, document_->textDocument()->findBlock(position).blockNumber()) : 0; }

void TextDraft::save(bool force, bool utf8) {
    if (saving_ || !document_) return;
    saving_ = true;
    emit savingChanged();
    const int revision = document_->textDocument()->revision();
    QtConcurrent::run(core::ioPool(), [path = path_, was = file_, text = current(), options = core::SaveOptions{force, utf8}] {
        return core::saveTextFile(path, was, text, options);
    }).then(this, [this, serial = serial_, revision](const core::SaveResult& r) {
        if (serial != serial_) return;
        saving_ = false;
        emit savingChanged();
        switch (r.how) {
            case core::Saved::Done:
                file_ = r.file;
                // What was typed meanwhile is not saved yet.
                if (document_ && document_->textDocument()->revision() == revision) document_->textDocument()->setModified(false);
                emit saved();
                break;
            case core::Saved::Changed: emit changed(false); break;
            case core::Saved::Gone: emit changed(true); break;
            case core::Saved::Unfit: emit unfit(); break;
            case core::Saved::Failed: emit failed(r.error); break;
        }
    });
}
