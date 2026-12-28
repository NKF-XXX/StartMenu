#pragma once
#include <QList>
#include <QWidget>
#include <functional>
#include <memory>

#include "settings/Sections.h"

class QAbstractButton;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;
class PageFade;
class QTimer;
class SettingRow;

// Окно настроек (StartMenu.exe --settings). Слева разделы и поиск, справа страница раздела.
// Любое изменение сразу применяется: через ~0,1 с сохраняется и уходит открытому меню и процессу трея.
// Разделы — src/settings/Section*.cpp, создаются при первом открытии. Инструкция — design/SETTINGS_API.md.
class SettingsWindow : public QWidget
{
    Q_OBJECT
public:
signals:
    void languageChanged(); // окно нужно пересоздать на новом языке

public:
    SettingsWindow();
    void lookFromMenu(unsigned packed); // в меню ведут ползунок непрозрачности
    void reloadFromDisk();     // меню поменяло settings.json (например, размер окна мышью)

    SettingsPage* sectionPage(int index) { return page(index); }
    int sectionCount() const { return int(m_sections.size()); }
    void showSection(int index, bool animate = true);
    bool m_swapped = false, m_found = false; // поиск: идёт повтор в другой раскладке, что-то нашлось
    void giveBack();   // «Вернуть как было»: меню и панель Windows; внизу появляется отмена
    void openSetting(const QString& rowId, bool focus = false); // открыть раздел, прокрутить к строке и подсветить её; focus — с клавиатуры
    void resetAll();                        // «Сбросить все настройки» — строка в «Копии и переносе»

protected:
    void closeEvent(QCloseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override; // Esc: очистить поиск → выйти из поля → закрыть
    bool eventFilter(QObject* o, QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void moveEvent(QMoveEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;

private:
    friend int runSettingsSelfTest(int argc, char* argv[]);

    QWidget* buildNav();
    QWidget* buildBottomBar();
    SettingsPage* page(int index);          // создаёт раздел при первом обращении
    void addCrossLinks(SettingsPage* p);    // кнопки «туда, где это задаётся» у строк с подсказкой
    void switchTo(QWidget* w, bool animate);
    void fixTabOrder(QWidget* page);        // Tab: поиск → разделы → контролы страницы → нижние кнопки
    void runSearch(const QString& text);
    void showChanged();                  // отбор поиска: только настройки, отличающиеся от умолчания
    struct Found
    {
        QString id, name, sub;             // sub — «раздел › вкладка · пояснение»
    };
    Found describe(int section, const SettingInfo& info);
    void openPanelElement(const QString& kindId);
    QList<QAbstractButton*> resultItems() const;
    void pickResult(int by);              // ↑↓ в поле поиска
    void focusRow(SettingRow* row);       // фокус на элемент найденной строки
    void showResults(const QString& header, const QList<Found>& found, const QStringList& terms, const QString& empty);
    void applyStyle();
    void resetSection();
    void resetTab(int section, int tab);   // кнопка у вкладки слева: без вопроса, но с отменой
    void applyReset(const std::function<void(Settings&, const Settings&)>& fn); // сброс, который можно отменить
    void undoReset();
    int m_undoSection = -1;                // чей сброс можно отменить; -1 — всех разделов
    void dropUndo();
    void updateUndo();                     // кнопка отмены — только там, где видно, что она вернёт
    void openPreview();
    void makeRoomForMenu();
    int sectionOf(const QString& rowId);

    SettingsContext* m_ctx = nullptr;
    QList<SectionDef> m_sections;
    QList<SectionIndex> m_indexes;          // индексы поиска (собираются один раз)
    QList<SettingsPage*> m_pages;           // nullptr — раздел ещё не открывали
    QList<QAbstractButton*> m_nav;
    class QScrollArea* m_navScroll = nullptr;
    QList<QWidget*> m_subs;                 // под каждым разделом — его вкладки списком (раскрыт только у открытого)
    void openSubs(int index);               // -1 — свернуть все
    QStackedWidget* m_stack = nullptr;
    PageFade* m_fade = nullptr;
    QLineEdit* m_search = nullptr;
    QLabel* m_searchIcon = nullptr;
    SettingsPage* m_results = nullptr;
    QVBoxLayout* m_resultsBox = nullptr;
    QWidget* m_navPanel = nullptr;
    QPushButton* m_changedBtn = nullptr; // «Изменённые настройки» внизу слева
    QWidget* m_bottom = nullptr;
    QPushButton* m_resetSection = nullptr;
    QPushButton* m_previewBtn = nullptr;
    QPushButton* m_undoBtn = nullptr;       // виден после сброса, пока окно открыто
    std::unique_ptr<Settings> m_before;
    int m_current = -1;
    int m_pick = -1;                        // выбранная стрелками строка поиска
    QString m_warnedLink; // недописанный адрес календаря, о котором уже предупредили
    bool m_previewStarted = false;
    int hitAt(const QPoint& global) const; // край окна или заголовок (HT…), 0 — обычное место
    void toggleFull();                   // на весь экран и обратно
    QWidget* m_caption = nullptr;        // свой заголовок: у окна с рамкой Windows прозрачного фона не бывает
    QRect m_normal;                      // место до разворота; пусто — не развёрнуто
    void refreshLook();                  // плотность, тема, акцент: перекрасить окно, если сменились
    void seeUnder();                     // что под окном: по нему светлая тема выбирает белый или тёмный текст
    QTimer* m_underTimer = nullptr;
    QColor m_under;
    bool m_pale = false, m_noBack = false, m_blurOn = false;
    unsigned m_sentBack = 0;
};
