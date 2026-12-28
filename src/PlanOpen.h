#pragma once
#include <QString>
#include <QStringList>

#include "PlanStore.h"

// Что открывает дело календаря: разбор вставленной ссылки, подписи поля и запуск. Сами ничего не отправляем.
namespace PlanOpen
{
    enum class Kind { App, File, Link, Chat, Scene }; // просто программа, файл, ссылка, чат Telegram, сцена из меню
    enum class Result { Ok, NoApp, NoFile, Refused }; // Refused — адрес не https и не из известных схем

    bool allowed(const QString& link);             // https и известные схемы (tg, discord, asanadesktop…); http, file, javascript — нет
    Plans::Target fromText(const QString& text);   // вставили ссылку («meet.google.com/abc» без https — тоже) или путь к файлу; пусто — не похоже
    Kind kind(const Plans::Target& t);

    // Подписи для окошка дня и плашки
    QString title(const Plans::Target& t);         // «Google Meet», «Telegram», «intro_v07.aep», «After Effects»
    QString fieldLabel(const Plans::Target& t);    // «Кому: @имя или ссылка на чат», «Файл: выберите или перетащите сюда», «Файл или ссылка»
    QString fieldHint(const Plans::Target& t);     // «Откроется чат, текст дела будет вписан», «Просто запустится программа»…

    // Чистая логика: какой адрес откроется. Telegram: tg://resolve?domain=…&text=…, программы нет — https://t.me/…
    QString address(const Plans::Target& t, const QString& text, bool appInstalled);

    Result check(const Plans::Target& t);          // без запуска; сетевой путь не проверяем (зависло бы) — считаем, что есть
    Result open(const Plans::Target& t, const QString& text); // не блокирует; в самопроверках и снимках ничего не запускает (WinShell::testRun)

    QStringList selfTest();
}
