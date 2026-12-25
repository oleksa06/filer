#include "textlines.h"

#include <QClipboard>
#include <QGuiApplication>

constexpr qsizetype kPiece = 1000;  // one huge line would freeze the layout

QList<TextLines::Line> TextLines::split(const QString& text) {
    QList<Line> out;
    for (QStringView line : QStringView(text).split(u'\n')) {
        if (line.endsWith(u'\r')) line.chop(1);
        do {
            qsizetype n = std::min(line.size(), kPiece);
            // Keep both halves of a surrogate pair in one piece.
            if (n < line.size() && line[n - 1].isHighSurrogate()) --n;
            out.append({line.first(n).toString(), n < line.size()});
            line = line.sliced(n);
        } while (!line.isEmpty());
    }
    return out;
}

void TextLines::setLines(const QList<Line>& lines) {
    if (lines.isEmpty() && lines_.isEmpty()) return;
    beginResetModel();
    lines_ = lines;
    endResetModel();
}

int TextLines::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(lines_.size()); }

QVariant TextLines::data(const QModelIndex& index, int role) const {
    if (role != Qt::DisplayRole || index.row() < 0 || index.row() >= lines_.size()) return {};
    return lines_[index.row()].text;
}

int TextLines::length(int row) const { return row >= 0 && row < lines_.size() ? int(lines_[row].text.size()) : 0; }

QPoint wordAround(const QString& t, int position) {
    // Marks and halves of surrogate pairs belong to the letters around them.
    const auto inWord = [&](int i) { return t[i].isLetterOrNumber() || t[i].isMark() || t[i].isSurrogate() || t[i] == u'_'; };
    int from = std::clamp(position, 0, int(t.size())), to = from;
    while (from > 0 && inWord(from - 1)) --from;
    while (to < t.size() && inWord(to)) ++to;
    return {from, to};
}

QPoint TextLines::wordAt(int row, int column) const {
    return row >= 0 && row < lines_.size() ? wordAround(lines_[row].text, column) : QPoint(column, column);
}

QPoint TextLines::placeOf(int row, int column) const {
    int line = 0;
    for (int i = 0; i < std::min(row, int(lines_.size())); ++i) {
        if (lines_[i].continues) continue;
        ++line;
    }
    for (int i = row - 1; i >= 0 && i < lines_.size() && lines_[i].continues; --i) column += int(lines_[i].text.size());
    return {column, line};
}

int TextLines::rowOf(int line) const {
    int row = 0;
    for (; row < lines_.size() && line > 0; ++row) line -= !lines_[row].continues;
    return std::min(row, int(lines_.size()) - 1);
}

QString TextLines::text(int row1, int column1, int row2, int column2) const {
    if (row1 > row2 || (row1 == row2 && column1 > column2)) {
        std::swap(row1, row2);
        std::swap(column1, column2);
    }
    if (row2 >= lines_.size()) {
        row2 = int(lines_.size()) - 1;
        column2 = length(row2);
    }
    QString out;
    for (int row = std::max(0, row1); row <= row2; ++row) {
        const Line& l = lines_[row];
        const int from = row == row1 ? column1 : 0;
        out += QStringView(l.text).mid(from, row == row2 ? column2 - from : -1);
        if (row != row2 && !l.continues) out += u'\n';
    }
    return out;
}

void TextLines::copy(int row1, int column1, int row2, int column2) const {
    if (const QString t = text(row1, column1, row2, column2); !t.isEmpty()) QGuiApplication::clipboard()->setText(t);
}
