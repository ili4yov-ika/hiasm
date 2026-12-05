#pragma once

#include <QString>

class QWidget;

struct CoreFtpSettings {
    QString host;
    int port;
    QString folder;
    QString site;
    QString user;
    QString password;
};

void openCoreFtp(QWidget *parent, const CoreFtpSettings &settings);
