#pragma once

#include <QLabel>
#include <QString>

// A file's place shown in one line at the right end of a toolbar: shortened in the middle when
// narrow (the start and the file name stay), drawn as a link; a click emits menuRequested at the
// label's bottom left (the owner shows the file's actions there).
class PathLabel : public QLabel {
    Q_OBJECT

public:
    explicit PathLabel(QWidget* parent = nullptr);

    void setPath(const QString& text, const QString& toolTip); // "" shows nothing
    QString path() const { return text_; }
    QSize sizeHint() const override;        // little: the toolbar's free room is given to it
    QSize minimumSizeHint() const override;

signals:
    void menuRequested(const QPoint& globalPosition);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void showElided();

    QString text_;
};
