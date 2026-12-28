#pragma once
#include <QStringList>
#include <QWidget>
#include <functional>

class QLabel;
class QLineEdit;
class QVBoxLayout;

// Свои сайты для поиска: «слово → адрес», строки с «Убрать», ниже — поля для нового
class SiteEditor : public QWidget
{
public:
    std::function<void()> onEdited;

    SiteEditor();
    void reload();

private:
    void add();
    void edited();

    QStringList m_shown;
    bool m_built = false;
    QVBoxLayout* m_list = nullptr;
    QWidget* m_new = nullptr;
    QLineEdit* m_word = nullptr;
    QLineEdit* m_url = nullptr;
    QLabel* m_hint = nullptr;
};
