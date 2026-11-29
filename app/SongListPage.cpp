#include "SongListPage.hpp"

#include "KeyTips.hpp"

#include "CollectionTabs.hpp"
#include "LabelFilterBox.hpp"
#include "PageHeader.hpp"
#include "SongFilterProxy.hpp"
#include "SongTableModel.hpp"

#include <QAction>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QSettings>
#include <QStandardItemModel>
#include <QTableView>
#include <QToolBar>
#include <QVBoxLayout>
#include <set>

SongListPage::SongListPage(SongTableModel* model, SongFilterProxy* proxy, QWidget* parent)
    : QWidget(parent), model_(model), proxy_(proxy) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // The heading and the actions on songs.
    header_ = createPageHeader(tr("Songs"), this);

    // The filters.
    auto* filters = new QToolBar(tr("Filter"), this);
    filters->setMovable(false);
    search_ = new QLineEdit(filters);
    search_->setPlaceholderText(keytips::withKey(tr("Search title, artist, key…"), QKeySequence::Find));
    search_->setClearButtonEnabled(true);
    search_->setMinimumWidth(320);
    connect(search_, &QLineEdit::textChanged, proxy_, &SongFilterProxy::setSearchText);
    filters->addWidget(search_);

    language_ = new QComboBox(filters);
    language_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    connect(language_, &QComboBox::currentIndexChanged, this,
            [this] { proxy_->setLanguage(language_->currentData().toString()); });
    filters->addWidget(language_);

    labelFilter_ = new LabelFilterBox(model_, filters);
    connect(labelFilter_, &LabelFilterBox::labelChanged, proxy_, &SongFilterProxy::setLabel);
    filters->addWidget(labelFilter_);

    // One choice instead of a checkbox per filter (they were never combined).
    show_ = new QComboBox(filters);
    show_->setObjectName(QStringLiteral("songListShow"));
    show_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    show_->addItem(tr("All songs"), Show::All);
    show_->addItem(tr("★ Favourites"), Show::Favourites);
    show_->addItem(tr("With tabs"), Show::Tabs);
    show_->setItemData(2, tr("Songs that include a score (\\lilypondfile)"), Qt::ToolTipRole);
    show_->addItem(tr("With TODOs"), Show::Todo);
    show_->setItemData(3, tr("Songs with a TODO comment, e.g. imported songs not checked yet"),
                       Qt::ToolTipRole);
    show_->addItem(tr("Recently added"), Show::Recent);
    show_->setItemData(4,
                       tr("Songs added in the last 30 days or not committed yet (the dates come "
                          "from git)"),
                       Qt::ToolTipRole);
    connect(show_, &QComboBox::currentIndexChanged, this, &SongListPage::applyShow);
    connect(model_, &SongTableModel::datesChanged, this, &SongListPage::updateRecentChoice);
    filters->addWidget(show_);
    filters->layout()->setSpacing(8);
    filters->setContentsMargins(6, 4, 6, 4);

    table_ = new QTableView(this);
    table_->setModel(proxy_);
    table_->setSortingEnabled(true);
    table_->sortByColumn(SongTableModel::Title, Qt::AscendingOrder);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->hide();
    QHeaderView* columns = table_->horizontalHeader();
    // Title and Artist take the room; the short columns are as wide as their contents.
    for (const int column : {SongTableModel::Title, SongTableModel::Artist, SongTableModel::Todo,
                             SongTableModel::Changes})
        columns->setSectionResizeMode(column, QHeaderView::Stretch);
    for (const int column :
         {SongTableModel::Favourite, SongTableModel::Language, SongTableModel::Key,
          SongTableModel::Tempo, SongTableModel::Meter, SongTableModel::Capo, SongTableModel::Tabs})
        columns->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    columns->resizeSection(SongTableModel::Labels, 160);
    columns->setMinimumSectionSize(28);                     // the ★ and Tabs columns stay narrow
    table_->setColumnHidden(SongTableModel::Changes, true); // until Check Songs
    table_->setColumnHidden(SongTableModel::Added, true);   // until Recently added
    // The optional columns: the ones the user chose (right-click on the header), by default those
    // most songs have a value in.
    columns->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(columns, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& position) { showColumnMenu(position); });
    applyColumns();
    // Click the ★ to toggle the favourite; right-click for the labels.
    connect(table_, &QAbstractItemView::clicked, this, [this](const QModelIndex& index) {
        if (index.column() != SongTableModel::Favourite)
            return;
        if (const auto* song = model_->song(proxy_->mapToSource(index).row()))
            emit favouriteClicked(song->path);
    });
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QWidget::customContextMenuRequested, this,
            &SongListPage::contextMenuRequested);
    connect(table_, &QAbstractItemView::activated, this, &SongListPage::songActivated);

    layout->addWidget(header_);
    // The collections (Chords, Tin whistle, …): the list shows one of them, or all.
    collections_ = new CollectionTabs(QStringLiteral("songList/collection"), this);
    collections_->setObjectName(QStringLiteral("songListCollections"));
    connect(collections_, &CollectionTabs::collectionChanged, proxy_,
            &SongFilterProxy::setCollection);
    auto* tabsRow = new QHBoxLayout;
    tabsRow->setContentsMargins(6, 4, 6, 0);
    tabsRow->addWidget(collections_);
    tabsRow->addStretch(1);
    layout->addLayout(tabsRow);
    layout->addWidget(filters);
    layout->addWidget(table_);
    updateLanguages();
    updateRecentChoice();
}

void SongListPage::setCollections(const std::vector<std::string>& collections) {
    collections_->setCollections(collections);
}

void SongListPage::addHeaderAction(QAction* action) {
    header_->addAction(action);
}

void SongListPage::focusSearch() {
    search_->setFocus();
    search_->selectAll();
}

void SongListPage::updateLanguages() {
    const QString current = language_->currentData().toString();
    std::set<QString> languages;
    for (int row = 0; row < model_->rowCount(); ++row) {
        // Every language of every song: also the ones a song is only tagged with.
        for (const QString& lang :
             model_->index(row, 0).data(SongTableModel::LanguageRole).toStringList())
            languages.insert(lang);
    }
    const QSignalBlocker blocker(language_);
    language_->clear();
    language_->addItem(tr("All languages"), QString{});
    for (const QString& lang : languages)
        language_->addItem(lang, lang);
    const int index = language_->findData(current);
    language_->setCurrentIndex(index >= 0 ? index : 0);
    proxy_->setLanguage(language_->currentData().toString());
}

void SongListPage::showScanResults(bool found) {
    table_->setColumnHidden(SongTableModel::Changes, false);
    if (show_->findData(Show::Changes) < 0) {
        show_->addItem(tr("With possible changes"), Show::Changes);
        show_->setItemData(show_->count() - 1,
                           tr("Songs the last Scan Songs found something in (this session)"),
                           Qt::ToolTipRole);
    }
    if (found)
        show_->setCurrentIndex(show_->findData(Show::Changes));
}

void SongListPage::selectSong(const std::filesystem::path& path) {
    const int row = model_->rowOf(path);
    if (row >= 0) {
        // A song of another collection than the tab shows (a new one): show all.
        if (!proxy_->mapFromSource(model_->index(row, 0)).isValid() && collections_->count() > 0)
            collections_->setCurrentIndex(0);
        const QModelIndex index = proxy_->mapFromSource(model_->index(row, 0));
        if (index.isValid()) {
            table_->selectRow(index.row());
            table_->setCurrentIndex(index);
            table_->scrollTo(index);
        }
    }
    table_->setFocus();
}

namespace {
// The columns the user can show or hide, with the names the settings keep them under.
struct OptionalColumn {
    SongTableModel::Column column;
    const char* name;
    bool shownByDefault;
};
constexpr OptionalColumn kOptionalColumns[] = {
    {SongTableModel::Language, "language", false}, {SongTableModel::Key, "key", true},
    {SongTableModel::Tempo, "tempo", false},       {SongTableModel::Meter, "meter", false},
    {SongTableModel::Capo, "capo", false},         {SongTableModel::Tabs, "tabs", true},
    {SongTableModel::Labels, "labels", true},      {SongTableModel::Todo, "todo", false},
    {SongTableModel::File, "file", false},
};
const auto columnsKey = QStringLiteral("songList/columns");

QStringList defaultColumns() {
    QStringList names;
    for (const auto& optional : kOptionalColumns)
        if (optional.shownByDefault)
            names << QString::fromLatin1(optional.name);
    return names;
}
} // namespace

QStringList SongListPage::shownColumns() const {
    return QSettings().value(columnsKey, defaultColumns()).toStringList();
}

void SongListPage::applyColumns() {
    const QStringList shown = shownColumns();
    for (const auto& optional : kOptionalColumns) {
        bool visible = shown.contains(QString::fromLatin1(optional.name));
        // "With TODOs" shows what the notes say, chosen or not.
        if (optional.column == SongTableModel::Todo && show_->currentData().toInt() == Show::Todo)
            visible = true;
        table_->setColumnHidden(optional.column, !visible);
    }
    // Sorted by a column just hidden: by title, as the list starts.
    if (QHeaderView* header = table_->horizontalHeader();
        table_->isColumnHidden(header->sortIndicatorSection()))
        table_->sortByColumn(SongTableModel::Title, Qt::AscendingOrder);
}

void SongListPage::showColumnMenu(const QPoint& position) {
    QMenu menu(this);
    const QStringList shown = shownColumns();
    for (const auto& optional : kOptionalColumns) {
        const QString name = QString::fromLatin1(optional.name);
        QAction* action = menu.addAction(
            model_->headerData(optional.column, Qt::Horizontal, Qt::DisplayRole).toString());
        action->setCheckable(true);
        action->setChecked(shown.contains(name));
        // "With TODOs" shows the TODO column whatever is chosen.
        if (optional.column == SongTableModel::Todo &&
            show_->currentData().toInt() == Show::Todo) {
            action->setChecked(true);
            action->setEnabled(false);
        }
        connect(action, &QAction::toggled, this, [this, name](bool on) {
            QStringList names = shownColumns();
            names.removeAll(name);
            if (on)
                names << name;
            QSettings().setValue(columnsKey, names);
            applyColumns();
        });
    }
    menu.addSeparator();
    connect(menu.addAction(tr("Default Columns")), &QAction::triggered, this, [this] {
        QSettings().remove(columnsKey);
        applyColumns();
    });
    menu.exec(table_->horizontalHeader()->viewport()->mapToGlobal(position));
}

void SongListPage::updateRecentChoice() {
    auto* items = qobject_cast<QStandardItemModel*>(show_->model());
    const int index = show_->findData(Show::Recent);
    if (!items || index < 0)
        return;
    items->item(index)->setEnabled(model_->hasDates());
}

void SongListPage::setShow(Show show) {
    const int index = show_->findData(show);
    if (index < 0)
        return;
    search_->clear();
    language_->setCurrentIndex(0);
    show_->setCurrentIndex(index);
    applyShow(); // also when it was the choice already
}

void SongListPage::applyShow() {
    const int show = show_->currentData().toInt();
    const bool recent = show == Show::Recent;
    if (recent != recentShown_) {
        QHeaderView* header = table_->horizontalHeader();
        if (recent) { // newest first; the sort the user had comes back afterwards
            sortColumnBefore_ = header->sortIndicatorSection();
            sortOrderBefore_ = header->sortIndicatorOrder();
            table_->setColumnHidden(SongTableModel::Added, false);
            table_->sortByColumn(SongTableModel::Added, Qt::DescendingOrder);
        } else {
            table_->setColumnHidden(SongTableModel::Added, true);
            table_->sortByColumn(sortColumnBefore_, sortOrderBefore_);
        }
        recentShown_ = recent;
    }
    proxy_->setRecentOnly(recent);
    proxy_->setFavouritesOnly(show == Show::Favourites);
    proxy_->setTabsOnly(show == Show::Tabs);
    proxy_->setTodoOnly(show == Show::Todo);
    proxy_->setChangesOnly(show == Show::Changes);
    applyColumns(); // the TODO column while "With TODOs" is chosen
}
