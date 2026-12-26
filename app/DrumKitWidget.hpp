#pragma once

#include <QPainterPath>
#include <QString>
#include <QWidget>
#include <string_view>
#include <vector>
#include <zub/core/drums.hpp>

// A drum kit for writing drum notes, in the fretboard's place while the score's cursor is in a drum
// staff: the pieces of zub::drums::kit() seen from the front. Clicks stage pieces (filled in the
// Highlight colour; one of a group, like the closed and the open hi-hat); the drums of the note
// selected in the score have a thick outline. Pieces are named by LilyPond's short names ("bd").
class DrumKitWidget : public QWidget {
    Q_OBJECT

public:
    explicit DrumKitWidget(QWidget* parent = nullptr);

    using Names = std::vector<std::string_view>;

    void setMarked(const Names& marked);
    const Names& marked() const { return marked_; }

    // The staged pieces, in the kit's order.
    const Names& staged() const { return staged_; }
    void toggleStaged(std::string_view name);
    void stage(std::string_view name);
    void setStaged(const Names& names); // exactly these, also several of one group
    void clearStaged() { setStaged({}); }

    // The piece under a widget point ("" for none), and a point on a piece, for tests.
    std::string_view pieceAt(const QPoint& point) const;
    QPoint pieceCenter(std::string_view name) const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    // The keys named in the tooltip (as shown to the user, from the tab's actions).
    void setKeyHints(const QString& insertKey, const QString& clearKey);

signals:
    void stagedChanged();
    void pieceClicked(int key);         // its General MIDI percussion key, for the sound
    void insertRequested();             // a double-click: insert everything staged
    void inputKey(const QString& text); // a key of note input, see ScoreInputBar::isInputKey

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool event(QEvent* event) override;

private:
    QPainterPath shapeOf(std::string_view name) const; // in widget coordinates

    Names marked_;
    Names staged_;
    std::string_view hover_;
    QString insertKey_, clearKey_;
};
