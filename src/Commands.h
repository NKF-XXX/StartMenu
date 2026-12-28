#pragma once
#include <QColor>
#include <QList>
#include <QRectF>
#include <QString>
#include <functional>

#include "AudioControl.h"
#include "Config.h"

class QObject;
class QPainter;

// Команды в поиске меню: «звук наушники», «громкость 30», «выключить микрофон», «тёмная тема», «заблокировать».
// Команда — обычный Item с адресом «cmd:…»; запускает её WinShell::launch, как и всё остальное.
// «cmd:menu:…» — команды самого меню («стиль», «новая группа»): окно меню выполняет их само или открывает настройки.
namespace Commands
{
    // Что сейчас включено: от этого зависит, что предлагать («Убрать звук» или «Вернуть звук»)
    struct State
    {
        QList<Audio::Device> outputs;
        bool hasSound = false, muted = false;
        int volume = -1;                       // 0…100
        bool hasMic = false, micMuted = false;
        bool hasWifi = false, wifiOn = false;
        bool hasBt = false, btOn = false;
        bool light = false;                    // светлая тема приложений Windows
        bool updatePending = false;            // обновление Windows ждёт перезагрузки
        QList<QPair<QString, QString>> timers; // идущие таймеры: ключ и название
    };
    void refresh(QObject* ctx, const std::function<void()>& radiosReady); // Wi-Fi и Bluetooth узнаются в фоне
    void setStateForTest(const State& s);      // дальше refresh ничего не читает

    struct Found
    {
        QList<Item> items;
        bool direct = false;                   // просят именно команду: два слова или начало первого слова названия («выкл…»)
    };
    Found find(const QString& query);
    // Строки окна настроек («подписи», «прозрачность») — «cmd:menu:row:<id>», не больше трёх.
    // То, что уже нашлось командой, не повторяется
    QList<Item> rows(const QString& query, const QList<Item>& commands);

    bool is(const QString& path);
    bool isMenu(const QString& path);      // команда о самом меню («виджет», «стиль»)
    bool isRow(const QString& path);       // строка окна настроек
    bool runsInMenu(const QString& path);  // выполняется в окне меню: новая группа, сайт, сцена, слой
    QString subtitle(const QString& path);
    void paintIcon(QPainter& p, const QString& path, const QRectF& box, const QColor& ink, const QColor& background);
    // Выключение, перезагрузка и выход — только со второго нажатия. false — нужно нажать ещё раз (показать askText)
    bool confirmed(const QString& path);
    QString askText(const QString& path);
    void run(const QString& path);
}
