#pragma once

#include <QWidget>

class SimplePage : public QWidget {
public:
    SimplePage(const QString& title, const QString& subtitle, const QString& body,
               const QString& badge, QWidget* parent = nullptr);
};
