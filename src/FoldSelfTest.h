#pragma once
#include <QString>

// --selftest-fold: сворачивание виджетов, перенос мышью между краями и на свободное место, отмена по Esc.
// Настройки и плитки — временные файлы, окна на экране не появляются. shotsDir — ещё и снимки n2-*.png.
int runFoldSelfTest(const QString& shotsDir);
int runFoldTileChecks(const QString& settingsFile);   // квадратики и полёт; сколько проверок не прошло
