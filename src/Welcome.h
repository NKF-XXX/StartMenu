#pragma once
#include <QHash>
#include <QIcon>
#include <QImage>
#include <QList>
#include <QPointer>
#include <QWidget>

#include "Config.h"
#include "WelcomeApply.h"

class QListWidget;
class QPushButton;
class QVBoxLayout;
class QComboBox;
class WizardScene;

// Что показать на картинке меню вместо примера: отмеченные программы и место под закреплённые из «Пуска»
struct PreviewApps
{
    QList<Item> apps;
    QHash<QString, QIcon> icons;    // путь → значок
    bool pins = false;
};

// Мастер первого запуска (StartMenu.exe --welcome; трей открывает его сам, если настроек ещё нет).
// Первый запуск: «С чего начать?» (три набора) или пять шагов. Повторный (настройки уже есть): сразу шаги
// с текущим выбором. До «Готово»/«Открыть меню» ничего не пишется: всё лежит в m_now.
class WelcomeWindow : public QWidget
{
    Q_OBJECT
public:
    WelcomeWindow(); // настройки уже прочитаны вызывающим

    // Превью меню: то же рисование, что и в меню, только с плитками-заглушками.
    static QImage renderPreview(int skin, bool fill, bool labels, int theme, qreal dpr, bool strip = true, bool clipboard = true,
                                const PreviewApps* own = nullptr);
    // strip — полоска плеера у поиска (виджет «Плеер» её заменяет), clipboard — кнопка буфера слева
    // Для проверки без показа: сохранить страницы мастера в PNG.
    void saveShots(const QString& dir, QSize size);

private:
    enum Page { Start, Style, Apps, Widgets, Panel, Done };

    void showPage(Page page);
    void rebuild();                  // страница строится заново: смена шага, языка, темы, стиля
    void restyle();                  // цвета окна — из выбранной темы
    QWidget* buildStart();
    QWidget* buildStep();
    void buildStyle(QVBoxLayout* v);
    void buildApps(QVBoxLayout* v);
    void buildWidgets(QVBoxLayout* v);
    void buildPanel(QVBoxLayout* v);
    void buildDone(QVBoxLayout* v);
    QWidget* themeSwitch(bool enabled);
    QComboBox* languageBox();
    void skipStep();                 // шаг остаётся как был
    void loadApps();
    void fillApps();
    void loadSomeIcons();
    void checkPopular();
    QList<Item> chosenApps() const;
    void updatePreviewApps();        // картинка шагов показывает выбранное, а не пример
    void finish(bool openMenu);
    void giveBack();                 // «Вернуть как было»: меню и панель Windows, мастер закрывается

    Wizard::Choice m_was, m_now;
    bool m_again = false;
    Page m_page = Start;
    bool m_fromStart = false;        // на шаги пришли с первой страницы — «Назад» с первого шага ведёт на неё
    QWidget* m_body = nullptr;
    QVBoxLayout* m_root = nullptr;
    QPushButton* m_primary = nullptr;
    QPointer<WizardScene> m_scene;

    QList<Item> m_allApps;
    QStringList m_checked;           // отмеченные программы (пути)
    QStringList m_popular;           // что отмечено по умолчанию
    QStringList m_pinned;            // уже в меню — показываем отмеченными и серыми
    QHash<QString, QIcon> m_icons;
    QPointer<QListWidget> m_list;
    int m_iconNext = 0;
    bool m_saved = false;
};
