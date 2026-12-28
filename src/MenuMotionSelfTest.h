#pragma once
#include <functional>

// Движения меню для --selftest-menu: прокрутка, нажатие и перенос плиток, уход меню, смена слоя
void runMenuMotionSelfTest(const std::function<void(bool, const char*)>& check);
