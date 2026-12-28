#pragma once
#include <QWidget>
#include <functional>
#include <memory>

class QDialog;
class QPushButton;
class QVBoxLayout;

// Свои островки: список папок с состоянием, «Создать из образца», папка, инструкция и окно разрешения для чужих
class IslandEditor : public QWidget
{
public:
    std::function<void()> onEdited; // поменялся состав панели

    IslandEditor();
    void reload();
    static std::unique_ptr<QDialog> askDialog(QWidget* parent, const QString& folder);

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    QString key() const;                 // что сейчас показано: поменялось — перестроить
    QWidget* makeRow(const QString& folder);
    void setPlaced(const QString& folder, bool on);
    void askAllow(const QString& folder);
    void addSample(int i);

    QVBoxLayout* m_list = nullptr;
    QPushButton* m_make = nullptr;
    class QTimer* m_poll = nullptr;
    QString m_shown;
};
