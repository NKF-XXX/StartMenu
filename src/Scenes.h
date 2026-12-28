#pragma once
#include <QDateTime>
#include <QList>
#include <QMargins>
#include <QPixmap>
#include <QRect>
#include <QString>
#include <QStringList>
#include <functional>

#include "Config.h"
#include "PlanStore.h"

class QWidget;

// «Сцены»: набор программ и мест их окон одной плиткой. Плитка обычная: path = "startmenu-scene:", состав — в args (JSON).
// Так старая версия программы файл не портит (args она сохраняет), а резервные копии items.json сцены включают.
// Аргументы командной строки и документы не сохраняются; заголовки окон — только когда у программы их несколько.
class QDialog;
namespace Ask { class Window; }

namespace Scenes
{
    enum class State { Normal, Maximized, Minimized };

    struct Entry
    {
        QString exe;              // полный путь программы
        QString aumid;            // приложения из Store: запуск и сравнение по нему
        QString title;
        QString monitor;          // имя устройства экрана (\\.\DISPLAY1)
        QRect rect;               // физические пиксели от левого верха рабочей области: обычное — видимая рамка, иначе — «нормальное» положение
        QSize work;               // размер рабочей области при сохранении
        int dpi = 96;
        State state = State::Normal;
        bool restoreMax = false;  // свёрнуто из развёрнутого
        bool placed() const { return !work.isEmpty(); }   // false — собрана из списка: место окна не задано, только открыть
        bool gone = false;        // не сохраняется: файла exe уже нет (программа обновилась в другую папку)
    };

    struct Window                 // открытое сейчас окно
    {
        quintptr hwnd = 0;
        Entry entry;              // где оно стоит
        QString app;              // название программы для списка
        bool admin = false;       // запущена от администратора — Windows двигать не даёт
    };

    struct Monitor
    {
        QString name;
        QRect full;
        QRect work;
        int dpi = 96;
        bool primary = false;
    };

    struct Spot
    {
        QRect rect;               // в экранных координатах
        int monitor = -1;
    };

    // ---------- чистые функции ----------
    QString toArgs(const QList<Entry>& entries);
    QList<Entry> fromArgs(const QString& args);
    bool sameProgram(const Entry& saved, const Entry& open);
    QList<int> match(const QList<Entry>& saved, const QList<Window>& open);      // для каждой записи — номер окна или -1
    QList<int> toLaunch(const QList<Entry>& saved, const QList<Window>& open);   // по одной записи на программу без единого окна
    Spot place(const Entry& saved, const QList<Monitor>& monitors);
    int waitSeconds(const QString& exe);
    void trimTitles(QList<Entry>& entries);   // заголовок нужен, только чтобы различать окна одной программы

    // ---------- плитка ----------
    bool isScene(const Item& item);
    Entry fromItem(const Item& item);         // программа из списка — без места окна
    QList<Entry> compose(const QList<Entry>& old, const QList<Item>& kept, const QList<Item>& added); // новый состав: у оставшихся места прежние
    Item makeItem(const QString& name, const QList<Entry>& entries);
    QList<Item> members(const Item& item);    // программы сцены без повторов — для значков 2×2
    QString title(const Entry& e);            // название программы, как в её файле: «Adobe After Effects 2026»
    QString shortTitle(const Entry& e);       // без имени издателя и года — для мелких подписей
    QString summary(const Item& item);        // подсказка: программы, что свёрнуто и когда запускали
    // Когда сцену запускали (widgets/scene-runs.json; в items.json не пишем — там только раскладка)
    QString lastRunText(const Item& item);    // «сегодня, 9:40», «вчера, 19:20», «23 дек.»; пусто — ещё не запускали
    QString whenText(const QDateTime& at, const QDateTime& now);
    void noteRun(const QString& args, const QDateTime& at);
    void moveRun(const QString& oldArgs, const QString& newArgs); // сцену обновили: время остаётся при ней
    void useRunsFile(const QString& file);    // для проверок и снимков
    // Сцена из дела календаря: в деле — только название, состав берём из меню в момент запуска
    QList<Item> all();                        // все сцены меню: слои, группы, папки; без повторов названий
    Item byName(const QString& name);         // пустая — такой уже нет
    Plans::Target target(const Item& scene);
    void renamed(const QString& oldName, const QString& newName); // дела со сценой узнают новое название
    void setTestScenes(const QList<Item>& list, bool on);
    QPixmap mosaic(const Item& scene, int px, qreal dpr, const std::function<QPixmap(const Item&, int)>& icon); // значки 2×2
    void start(const Item& item);             // открыть сцену отдельным процессом (--run-scene): меню не ждёт

    // ---------- Windows ----------
    QList<Monitor> monitors();
    QList<Window> openWindows();              // сверху вниз по порядку окон; свои и служебные не входят
    bool moveToMonitor(quintptr hwnd, const QString& monitor); // то же место и размер на другом экране; false — Windows не дала
    void run(const QList<Entry>& entries);    // в процессе --run-scene: ждёт окна и расставляет
    int runFromCommandLine(const QString& base64);

    // ---------- диалог ----------
    // preset — прежний состав (для «Обновить»): отмечены окна его программ; пусто — отмечены все.
    QList<Entry> chosen(const QDialog& dlg, const QList<Window>& open, const QList<Entry>& preset); // отмеченное в диалоге
    void buildDialog(Ask::Window& dlg, const QString& name, const QList<Window>& open, const QList<Entry>& preset);
    bool askScene(QWidget* parent, QString& name, const QList<Entry>& preset, QList<Entry>& out);

    // ---------- служебное (ScenesSelfTest.cpp) ----------
    int selfTest();
    QList<Window> demoWindows();              // выдуманные окна для снимка диалога
    Item demoScene();
}
