#pragma once
#include "MenuPane.h"
#include <QDate>
#include <QList>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <functional>

namespace WhatsNew
{
struct Note
{
    QString lead;           // главное, выделено
    QString text;           // пояснение после него
    bool heading = false;   // название раздела (в lead)
};

// Пункты, зашитые в программу; пусто — для этой версии их нет
QStringList bulletsFor(const QString& version);
// Описание выпуска с GitHub → пункты на языке программы. Русский раздел лежит в <details>, остальным — английский
QList<Note> parse(const QString& markdown, bool russian);
QList<Note> plain(const QStringList& bullets);
}

void runWhatsNewSelfTest(const std::function<void(bool, const char*)>& check);

// Карточка обновления на стекле меню. Два вида:
// «Доступна версия…» — по щелчку на номере версии, с кнопкой «Обновить»;
// «Что нового в версии…» — один раз после обновления, с кнопкой «Понятно».
class WhatsNewCard : public QWidget
{
    Q_OBJECT
public:
    explicit WhatsNewCard(QWidget* parent);
    void setContent(const QString& version, const QDate& date, const QList<WhatsNew::Note>& notes);
    void setOffer(const QString& version, const QDate& date, const QString& current, const QList<WhatsNew::Note>& notes, bool loading);
    void placeIn(const QRect& area); // правый нижний угол области (экранные координаты, с отступом)
    void showCard();

signals:
    void dismissed(bool dontShowAgain); // закрыли; true — поставили «Больше не показывать»
    void updateRequested();

protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent*) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    enum Hot { None, Button, Link, Close, Check, Later };
    bool m_offer = false, m_loading = false, m_dontShow = false;
    QString m_version, m_current;
    QDate m_date;
    QList<WhatsNew::Note> m_notes;
    QRect m_button, m_link, m_close, m_check, m_later, m_list;
    int m_listH = 0;      // высота всех пунктов
    int m_scroll = 0, m_maxH = 640;
    int m_hover = None;
    MenuPane m_pane;

    void relayout();
    int layoutNotes(QPainter* p, int top) const; // без p — только посчитать высоту
    int hotAt(const QPoint& pos) const;
    QString subtitle() const;
};
