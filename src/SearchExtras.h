#pragma once
#include <QList>
#include <QString>

#include "Config.h"

// Дополнительные результаты поиска, кроме приложений:
// калькулятор («12*3,5» → «= 42»), страницы «Параметров Windows», поиск файлов и поиск в интернете.
namespace SearchExtras
{
    bool calculate(const QString& expr, double& result); // true, если это выражение и оно посчиталось
    // Запрос + его варианты: латиница по-русски («фото» → «foto», «photo»), набор не в той раскладке («ыеуфь» → «steam»).
    QStringList variants(const QString& query);
    bool typo(const QString& name, const QString& query);   // «браузр», «дизиан»: слово названия с одной-двумя ошибками
    QList<Item> top(const QString& query);                // ставится в начало списка (калькулятор)
    QList<Item> settings(const QString& query);           // подходящие страницы «Параметров»
    QList<Item> tail(const QString& query);               // в конец: файлы и интернет
    QList<Item> files(const QString& query);              // «Найти файлы…» (поиск Проводника)
    QList<Item> web(const QString& query);                // «Искать в интернете»

    // Поисковики для «… в интернете»: ключ настройки searchEngine, название, адрес до текста запроса
    struct Engine
    {
        const char* id;
        const char* name;
        const char* url;
    };
    QList<Engine> engines();
    bool validEngine(const QString& own);                // свой адрес: http(s) и «%s» на месте запроса
    inline constexpr int SitesMax = 20;                  // свои сайты (Settings::searchSites)
    QString siteUrl(const QString& typed);               // адрес страницы поиска: «test» → «%s»; не годится — пусто
    QString siteName(const QString& url);                // «github.com»
    QString webUrl(const QString& engine, const QString& query);
    QList<Item> site(const QString& query);              // «ютуб котики», «вики Рим», «карты Казань», «перевод apple» — сразу на нужном сайте

    // Результаты поиска секциями: калькулятор · лучшее совпадение · приложения · проекты · параметры · найденные файлы · ссылки.
    // Команды: commandsTop — первыми (Enter выполняет), иначе после программ и проектов.
    // Files и Web — не результаты, а ссылки «продолжить поиск»: в счёт «Найдено» они не входят.
    // Guess — догадка по опечатке («Возможно, вы искали»): не лучшее совпадение, не выбрана сама и в счёт не входит.
    // Docs — сами найденные файлы (FileSearch.h): считаются, но «лучшим совпадением» не становятся.
    // Rows — строки окна настроек StartMenu: после программ и команд, в области «Параметры»
    enum class Kind { Calc, Commands, Best, Windows, Apps, Projects, Settings, Docs, Guess, Files, Web, Rows };
    struct Section
    {
        Kind kind;
        Kind origin;     // у «лучшего совпадения» — чем оно было на самом деле (Apps / Settings)
        int first = 0;   // индекс первого элемента в общем списке
        int count = 0;
    };
    struct Arranged
    {
        QList<Item> items;
        QList<Section> sections;
    };
    Arranged arrange(QList<Item> apps, QList<Item> settings, const QList<Item>& calc, const QList<Item>& files,
                     QList<Item> web, QList<Item> projects = {}, const QList<Item>& commands = {}, bool commandsTop = false,
                     const QList<Item>& docs = {}, const QList<Item>& windows = {}, const QList<Item>& guesses = {},
                     const QList<Item>& rows = {});
    // Вкладка «Файлы»: проекты, найденные файлы и последней строкой «в Проводнике»
    Arranged arrangeFiles(const QList<Item>& projects, const QList<Item>& docs, const QList<Item>& files);
    int found(const Arranged& a);                        // сколько настоящих результатов
    int foundIn(const Arranged& a, int scope);           // из них в области (0 — все)
    int linksStart(const Arranged& a);                   // первый элемент-ссылка, -1 — ссылок нет
    int firstChoice(const Arranged& a);                  // что выбрано под Enter: первый элемент, но не догадка
    // Области Ctrl+1…4: 0 «Все», 1 «Приложения», 2 «Параметры», 3 «Файлы»
    constexpr int kScopes = 4;
    int scopeOf(Kind origin);
    int scopeOfItem(const Arranged& a, int item);         // в какой области лежит элемент (0 — «Все»)
    int scopeStart(const Arranged& a, int scope);         // первый элемент области, -1 — области в результатах нет
}
