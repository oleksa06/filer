// The rows of one folder. Disk work and sorting happen in dirreader.h; the
// model only turns snapshots into minimal row changes. It does not care where
// a change came from, so stage 2 operations can feed it as well as a re-read.
#pragma once

#include <QAbstractListModel>
#include <QFutureWatcher>
#include <QSet>
#include <QTimer>

#include "core/dirreader.h"
#include "core/foldersizer.h"
#include "core/namesearch.h"

namespace core {

class DirModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY stateChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchChanged)  // still looking below the folder
    Q_PROPERTY(bool truncated READ truncated NOTIFY searchChanged)
    Q_PROPERTY(QString searchError READ searchError NOTIFY searchChanged)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY countChanged)

public:
    enum State { Idle, Loading, Ready, Failed };
    Q_ENUM(State)
    enum Role { NameRole = Qt::UserRole + 1, IconRole, KindRole, SizeRole, DateRole, IsDirRole, IsLinkRole, DimRole, ThumbRole, WhereRole };
    Q_ENUM(Role)

    explicit DirModel(QObject* parent = nullptr);
    ~DirModel() override;

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(rows_.size()); }
    int hiddenCount() const { return options_.words.isEmpty() ? int(all_.size() - rows_.size()) : 0; }
    bool searching() const { return searchTimer_.isActive() || search_.running(); }
    bool truncated() const { return search_.truncated(); }
    QString searchError() const { return search_.errorText(); }
    State state() const { return state_; }
    QString errorText() const { return error_ ? errnoText(error_) : QString(); }
    int error() const { return error_; }

    // The rows of the previous folder stay until the first rows of the new
    // one arrive, so rowsPath() can lag behind path() for a moment.
    void setPath(const QByteArray& path, const QStringList& words = {});
    QByteArray path() const { return path_; }
    QByteArray rowsPath() const { return rowsPath_; }
    void reload();

    // Narrows the rows to names with these words, and adds what is found deeper.
    void setWords(const QStringList& words);
    bool settled() const { return rowsPath_ == path_ && rowsOptions_ == options_; }  // rows are up to date

    void setOptions(ViewOptions options);
    ViewOptions options() const { return options_; }

    // Rows on screen that show a size; folders among them get counted. An empty
    // range means sizes are not shown. Sorting by size counts every folder.
    Q_INVOKABLE void setSizeWindow(int first, int last);

    const Entry* entry(int row) const;
    QByteArray entryPath(int row) const;
    int rowOf(const QByteArray& name) const;

signals:
    void countChanged();
    void stateChanged();
    void searchChanged();
    void rowsAboutToBeReplaced();  // around any batch of row changes
    void rowsReplaced();
    void renamed(const QByteArray& from, const QByteArray& to);  // before the rows follow

private:
    void start(QFuture<Snapshot> job);
    void apply(const Snapshot& snap);
    void setRows(const EntryList& rows, bool forceReset);
    void setState(State s, int error = 0);
    void patch();
    void restartSearch();
    void onFound(const EntryList& entries);
    void requestSizes();
    void onCounted(const QByteArray& path, qint64 bytes);
    void rearrange();
    QVariant sizeText(const Entry& e) const;

    QByteArray path_, rowsPath_;
    ViewOptions options_, rowsOptions_;
    EntryList all_;    // everything in the folder
    EntryList here_;   // the visible part of it, in order
    EntryList found_;  // search results from deeper, in order
    QSet<QByteArray> foundNames_;
    EntryList rows_;   // here_ and found_
    NameSearch search_;
    QTimer searchTimer_;
    State state_ = Idle;
    int error_ = 0;
    QFutureWatcher<Snapshot> watcher_;
    QTimer clearTimer_;

    DirWatch watch_;
    QSet<QByteArray> touched_;   // changed on disk, not looked at yet
    QSet<QByteArray> patching_;  // being looked at
    QTimer patchTimer_;

    FolderSizer sizer_;
    FolderSizes sizes_;           // of the folders in rowsPath_
    QSet<QByteArray> fresh_;      // counted since this folder was opened
    int sizeFirst_ = -1, sizeLast_ = -1;
    QTimer sizeTimer_, resortTimer_;
};

}  // namespace core
