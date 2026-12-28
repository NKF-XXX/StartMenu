#pragma once
#include <functional>

// Проверки меню для --selftest-dock и --selftest-menu (настройки и плитки — только временные)
// «+» в группах, номера по Alt, кнопка «Все приложения», ряд «Недавнее»
void runMenuPanelSelfTest(const std::function<void(bool, const char*)>& check);
void runMenuFixSelfTest(const std::function<void(bool, const char*)>& check);
void runStdButtonsSelfTest(const std::function<void(bool, const char*)>& check);
