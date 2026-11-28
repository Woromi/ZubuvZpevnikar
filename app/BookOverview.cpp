#include "BookOverview.hpp"

#include "StatusColors.hpp"
#include "convert.hpp"

#include <QBrush>
#include <QColor>
#include <QEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace {
constexpr int nameRole = Qt::UserRole;     // the song's input name
constexpr int pathRole = Qt::UserRole + 1; // its file ("" not in the library)
} // namespace

BookOverview::BookOverview(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    heading_ = new QLabel(this);
    heading_->setObjectName(QStringLiteral("overviewHeading"));
    QFont font = heading_->font();
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() * 1.3);
    heading_->setFont(font);
    heading_->setWordWrap(true);
    layout->addWidget(heading_);
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("overviewTree"));
    tree_->setHeaderHidden(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(tree_, 1);
    auto* buttons = new QHBoxLayout;
    remove_ = new QPushButton(tr("Remove from Songbook"), this);
    refresh_ = new QPushButton(tr("Refresh", "check the songbook again"), this);
    refresh_->setToolTip(tr("Check the songbook again (songs edited outside the app)"));
    buttons->addWidget(remove_);
    buttons->addStretch(1);
    buttons->addWidget(refresh_);
    layout->addLayout(buttons);

    connect(tree_, &QTreeWidget::itemSelectionChanged, this, &BookOverview::updateButtons);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        const QString path = item->data(0, pathRole).toString();
        if (item->parent() && !path.isEmpty())
            emit openSongRequested(toPath(path));
    });
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QTreeWidgetItem* item = tree_->itemAt(at);
        if (!item || !item->parent())
            return; // a check's row, not a song
        if (!item->isSelected()) {
            tree_->clearSelection();
            item->setSelected(true);
        }
        QMenu menu(tree_);
        const QString path = item->data(0, pathRole).toString();
        if (!path.isEmpty())
            connect(menu.addAction(tr("Open Song")), &QAction::triggered, this,
                    [this, path] { emit openSongRequested(toPath(path)); });
        if (removeEnabled_ && !selectedNames().empty())
            connect(menu.addAction(remove_->text()), &QAction::triggered, this,
                    [this] { emit removeRequested(selectedNames()); });
        if (!menu.isEmpty())
            menu.exec(tree_->viewport()->mapToGlobal(at));
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        const auto names = selectedNames();
        if (!names.empty())
            emit removeRequested(names);
    });
    connect(refresh_, &QPushButton::clicked, this, &BookOverview::refreshRequested);
    updateButtons();
}

void BookOverview::setChecks(const QString& bookId, const QString& heading, bool ready,
                             const std::vector<Check>& checks) {
    // Rows the user collapsed stay collapsed on a refresh of the same book (an empty row is no
    // choice of the user's); another book starts open.
    if (bookId != bookId_) {
        collapsed_.clear();
        bookId_ = bookId;
    } else {
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
            const QTreeWidgetItem* row = tree_->topLevelItem(i);
            const QString title = row->data(0, nameRole).toString();
            std::erase(collapsed_, title);
            if (row->childCount() > 0 && !row->isExpanded())
                collapsed_.push_back(title);
        }
    }
    const std::vector<QString> collapsed = collapsed_;
    ready_ = ready;
    checks_ = checks;
    heading_->setText(heading);
    heading_->setStyleSheet(ready ? QStringLiteral("color: #2e7d32;") : QString());
    tree_->clear();
    const auto markRow = [](QTreeWidgetItem* row, statuscolors::Mark mark, const QString& text) {
        row->setIcon(0, statuscolors::markIcon(mark));
        row->setText(0, text);
    };
    // Only the checks that found something; the others are one grey line at the end.
    QStringList passed;
    for (const Check& check : checks) {
        if (check.songs.empty()) {
            passed << check.title;
            continue;
        }
        const auto mark = check.severity == Severity::Blocker ? statuscolors::Mark::Error
                          : check.severity == Severity::ToFix ? statuscolors::Mark::Warning
                                                              : statuscolors::Mark::Note;
        auto* row = new QTreeWidgetItem(tree_);
        markRow(row, mark, QStringLiteral("%1 (%2)").arg(check.title).arg(check.songs.size()));
        row->setData(0, nameRole, check.title);
        row->setFlags(Qt::ItemIsEnabled);
        QFont bold = row->font(0);
        bold.setBold(check.severity != Severity::Note);
        row->setFont(0, bold);
        const QColor color = check.severity == Severity::Blocker ? statuscolors::error(palette())
                             : check.severity == Severity::ToFix ? statuscolors::warning(palette())
                                                                 : palette().color(QPalette::Text);
        row->setForeground(0, color);
        for (const Song& song : check.songs) {
            auto* item = new QTreeWidgetItem(row, {song.text});
            item->setData(0, nameRole, toQString(song.inputName));
            item->setData(0, pathRole, toQString(song.path));
            item->setToolTip(0, toQString(song.inputName));
            // A song the library does not have: marked as on the Contents tab.
            if (song.path.empty() && check.severity == Severity::Blocker) {
                item->setForeground(0, statuscolors::error(palette()));
                item->setIcon(0, statuscolors::markIcon(statuscolors::Mark::Error));
            }
        }
        row->setExpanded(std::find(collapsed.begin(), collapsed.end(), check.title) ==
                         collapsed.end());
    }
    if (!passed.isEmpty()) {
        auto* row = new QTreeWidgetItem(tree_);
        markRow(row, statuscolors::Mark::Passed,
                tr("%n check(s) passed", nullptr, static_cast<int>(passed.size())));
        row->setToolTip(0, passed.join(QLatin1Char('\n')));
        row->setFlags(Qt::ItemIsEnabled);
        row->setForeground(0, palette().brush(QPalette::Disabled, QPalette::Text));
    }
    updateButtons();
}

void BookOverview::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && !bookId_.isEmpty())
        setChecks(bookId_, heading_->text(), ready_, std::vector<Check>(checks_));
}

void BookOverview::setRemoveEnabled(bool enabled) {
    removeEnabled_ = enabled;
    updateButtons();
}

std::vector<std::string> BookOverview::selectedNames() const {
    std::vector<std::string> names;
    for (const QTreeWidgetItem* item : tree_->selectedItems()) {
        if (!item->parent())
            continue;
        const std::string name = toStdString(item->data(0, nameRole).toString());
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end())
            names.push_back(name);
    }
    return names;
}

void BookOverview::updateButtons() {
    remove_->setVisible(removeEnabled_ && !selectedNames().empty());
}
