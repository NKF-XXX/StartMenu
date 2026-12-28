#pragma once
#include <QColor>
#include <QDialog>
#include <QString>
#include <functional>
#include <memory>

class QVBoxLayout;
class QWidget;

// Вопросы, сообщения и ввод названия — одним видом во всей программе (цвета темы, без системного заголовка).
// На кнопке — само действие («Удалить»), а не «Да».
namespace Ask
{
// Каркас любого нашего окна поверх меню и настроек: цвета темы, крупный заголовок внутри, тянется за пустое место
class Window : public QDialog
{
public:
    // css — свой стиль вместо общего. Менять его потом нельзя: часть детей остаётся с прежним
    Window(QWidget* parent, const QString& title, const QString& css = {});
    QVBoxLayout* body() const { return m_body; } // заголовок уже стоит первым

protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;
    void mousePressEvent(QMouseEvent*) override;

private:
    QVBoxLayout* m_body = nullptr;
};

enum class Kind { Normal, Danger }; // Danger — теряется сделанное: Enter нажимает «Отмена»

bool confirm(QWidget* parent, const QString& title, const QString& text, const QString& action, Kind kind = Kind::Normal);
void tell(QWidget* parent, const QString& title, const QString& text);
// Ввод строки; false — отменили. Пробелы по краям убраны, пустую не принимает
bool text(QWidget* parent, const QString& title, const QString& label, QString& value);
// Адрес и название сайта одним окном: название подставляется из адреса, пока его не правили руками
using Suggest = std::function<QString(const QString& url)>;
bool site(QWidget* parent, const QString& title, QString& url, QString& name, const Suggest& suggest);
std::unique_ptr<QDialog> makeSite(QWidget* parent, const QString& title, const QString& url, const QString& name, const Suggest& suggest);
// Выбор цвета; пустой QColor — отменили
QColor color(QWidget* parent, const QString& title, const QColor& was, bool alpha = false);
std::unique_ptr<QDialog> makeColor(QWidget* parent, const QString& title, const QColor& was, bool alpha);

// Сам диалог без показа: для снимков и самопроверки. value — с полем ввода, action пустой — только «Понятно»
std::unique_ptr<QDialog> make(QWidget* parent, const QString& title, const QString& text, const QString& action, Kind kind, const QString* value = nullptr);
}
