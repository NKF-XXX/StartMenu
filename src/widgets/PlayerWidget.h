#pragma once
#include <QPointer>

#include "WidgetBase.h"

class MediaPlayer;

// Виджет «Плеер»: тот же MediaPlayer, что в строке поиска и над меню, только внутри свободной панели.
// Пока виджет включён и нашёл место, меню переносит плеер сюда (attach) и не показывает панель над меню.
// Вид по размеру: низкий — компактная строка, высокий — карточка (большая обложка, ползунок, кнопки).
class PlayerWidget : public WidgetBase
{
    Q_OBJECT
public:
    explicit PlayerWidget(QWidget* owner);

    static QString widgetId() { return QStringLiteral("player"); }
    static QString widgetTitle();

    QString id() const override { return widgetId(); }
    QString title() const override { return widgetTitle(); }
    bool hasOwnTitle() const override { return false; }   // заголовок рисует основа
    bool titleFits() const override;
    QString heading() const override { return foldTitle(); }
    QSize defaultSize() const override;
    QSize minSize() const override;

    // Плеер переезжает сюда (можно вызывать много раз — пересчитает раскладку и покажет/спрячет плеер)
    void attach(MediaPlayer* media);

    // свёрнутый вид
    QString foldTitle() const override;
    QString foldSummary() const override;
    void paintFoldIcon(QPainter& p, const QRectF& r, const QColor& c) const override;
    int foldPollMs() const override { return isRow() ? 1000 : 2000; }
    FoldInfo foldInfo() const override;
    RowInfo rowInfo() const override;
    QString foldHint() const override;
    bool foldMiddle() override;
    void foldMenu(QMenu& menu) override;
    void foldChanged(bool folded) override;
    void asleepChanged(bool asleep) override;

protected:
    void paintContent(QPainter& p) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void relayout();

    QPointer<MediaPlayer> m_media;
};
