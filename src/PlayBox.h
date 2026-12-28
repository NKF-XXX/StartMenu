#pragma once
#include "Config.h"

#include <QString>
#include <QStringList>

// Песочница для проверки «руками» без мыши и файлов владельца: StartMenu.exe --play <папка> [--fresh] [--lang код] [--light].
// Меню, настройки и мастер живут на отдельном невидимом рабочем столе Windows, в процессе с урезанными правами:
// он не может запускать программы, менять реестр и чужие файлы, читать буфер, выключать компьютер.
// Команды — в <папка>/cmd.txt, ответ — out.txt и screen.png (см. design/PLAYBOX.md).
namespace PlayBox
{
    bool active();                          // мы внутри песочницы
    void log(const QString& line);          // в ответ: «запуск: …»
    QList<Item> apps();                     // выдуманный список программ вместо настоящего
    void self(const QStringList& args);     // вместо запуска себя с ключом — открыть окно здесь
    int host(const QString& dir, const QStringList& args);   // снаружи: собрать песочницу и ждать
    int inner(int argc, char* argv[]);      // внутри
}
