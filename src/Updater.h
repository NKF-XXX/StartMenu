#pragma once
#include <QDate>
#include <QString>
#include <functional>
#include <optional>

// Проверка обновлений: раз в сутки спрашиваем GitHub о последнем выпуске.
// Ответ лежит в %LOCALAPPDATA%/StartMenu/update.json — его читают меню (точка на «Параметрах») и окно настроек.
namespace Updater
{
struct Info
{
    QString version;   // «1.0.1»
    QString page;      // страница выпуска на GitHub
    QString installer; // прямая ссылка на установщик .exe (может быть пустой)
    QString sha256;    // контрольная сумма установщика от GitHub (hex); без неё ставить не будем
    QDate date;        // когда вышла
    QString notes;     // описание выпуска (markdown)
};

QString currentVersion();
QString feedbackUrl();               // форма отзыва без регистрации, на языке программы
std::optional<Info> available();     // есть версия новее текущей (по сохранённому ответу)
std::optional<Info> release(const QString& version); // сохранённый ответ, если он про эту версию
std::optional<Info> visible();       // то же, но без версии, о которой попросили не напоминать (точки, надпись)
// Проверить в фоне. force=false — не чаще раза в 30 минут. done вызывается в главном потоке.
void check(bool force, std::function<void(bool ok)> done = {});
// Скачать установщик и запустить; не вышло — открыть страницу выпуска. done — в главном потоке.
// quiet — без окон и сообщений (для автообновления: меню само перезапустится)
void install(const Info& info, std::function<void(bool ok)> done = {}, bool quiet = false);
bool userIsFree(); // не игра на весь экран и не презентация — тогда можно ставить обновление молча
}
