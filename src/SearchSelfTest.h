#pragma once
#include <QStringList>
#include <functional>

// Проверки поиска (счёт, оранжевый, правая часть, клавиатура), недавних проектов и видеопамяти — часть --selftest-menu.
void runSearchSelfTest(const std::function<void(bool, const char*)>& check);
// Поиск файлов: экранирование, порядок, устаревший ответ, выбор при приходе файлов, работа без службы (тоже в --selftest-menu)
void runFileSearchSelfTest(const std::function<void(bool, const char*)>& check);
// Настоящий индекс: только число результатов и время
int measureFileIndex(const QStringList& queries);
// Выдуманные проекты, программы и файлы для снимков (--render … --demo)
void useDemoProjects(class StartWindow* window);
