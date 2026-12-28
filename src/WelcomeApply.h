#pragma once
#include <QList>
#include <QRect>
#include <QString>
#include <QStringList>

#include "Config.h"

struct Settings;

// Выбор мастера первого запуска и его применение — чистые функции (без файлов, реестра и окон),
// их проверяет --selftest-settings. Всё на диск пишет только WelcomeWindow по «Готово».
namespace Wizard
{
    struct Choice
    {
        int skin = 1;
        int theme = 2;
        bool labels = true;
        bool fill = false;
        QString language = QStringLiteral("auto");
        QStringList widgets;        // id из widgetIds()
        bool taskbar = false;
        QStringList panel;          // островки панели, id из panelIds()
        bool winKey = true;
        bool autostart = false;
        bool windowsPins = true;
        bool start11 = true;

        bool operator==(const Choice&) const = default;
    };

    enum Set { MenuOnly, MenuAndPanel };        // карточки первой страницы; виджеты — отдельным шагом

    QStringList panelIds();                     // какие островки предлагает мастер, по порядку; остальные он не трогает
    QStringList widgetIds();                    // что предлагает мастер, по порядку
    // Что сейчас: again = false — первый запуск («Только меню», без виджетов), true — уже настроено, показываем как есть
    Choice current(const Settings& s, bool autostart, bool again);
    void applySet(Choice& c, Set set);          // только панель: выбранные виджеты остаются
    // was — то, с чего мастер начал. При повторном проходе пишется только изменённое.
    void apply(Settings& s, const Choice& was, const Choice& now, bool again);
    // «Вернуть как было»: Win и «Пуск» открывают меню Windows, своя панель убрана. Плитки, вид и виджеты не трогает
    void giveBack(Settings& s);
    bool givenBack(const Settings& s);
    // Где виджеты окажутся рядом с меню — те же правила, что у StartWindow::planWidgets: справа, потом слева,
    // не поместился — квадратик над меню. Координаты от левого верхнего угла меню.
    struct Spot
    {
        QString id;
        int side = 0;               // 1 — слева, 2 — справа, 0 — квадратик
        QRect rect;
    };
    QList<Spot> place(const QStringList& widgets, const QSize& menu, int screenWidth);
    // Ширина меню для первого запуска: чуть уже, если иначе виджетам не хватает места по бокам экрана
    int menuWidth(const QStringList& widgets, int width, int screenWidth);
    // Программы — в «Избранное» (есть такая группа — дописываем в неё), уже закреплённые пропускаем. Сколько добавлено.
    int addFavorites(QList<Layout>& layouts, int active, const QList<Item>& apps, const QString& title);
    bool isPinned(const QList<Layout>& layouts, const Item& app);
}
