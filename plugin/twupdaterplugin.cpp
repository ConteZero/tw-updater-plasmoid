/*
 *   Copyright (C) 2019 by Michele Cherici <contact@contezero.com> 
 *   This program is free software; you can redistribute it and/or modify
 *   it under the terms of the GNU Library General Public License as
 *   published by the Free Software Foundation; either version 2, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details
 *
 *   You should have received a copy of the GNU Library General Public
 *   License along with this program; if not, write to the
 *   Free Software Foundation, Inc.,
 *   51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#include "twupdaterplugin.h"
#include "updaterBackend.h"

#include <QtQml>
#include <QFile>
#include <QTextStream>
#include <QDateTime>

void myMessageOutput(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    Q_UNUSED(context); 

    QFile outFile(QStringLiteral("/tmp/twupdater_debug.log"));
    if (outFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream stream(&outFile);
        QString time = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss.zzz"));
        
        switch (type) {
        case QtDebugMsg:
            stream << "[" << time << "] [DEBUG] " << msg << "\n";
            break;
        case QtInfoMsg: // Aggiunto per risolvere il warning del case mancante
            stream << "[" << time << "] [INFO] " << msg << "\n";
            break;
        case QtWarningMsg:
            stream << "[" << time << "] [WARNING] " << msg << "\n";
            break;
        case QtCriticalMsg:
            stream << "[" << time << "] [CRITICAL] " << msg << "\n";
            break;
        case QtFatalMsg:
            stream << "[" << time << "] [FATAL] " << msg << "\n";
            break;
        }
    }
}

void TwupdaterPlugin::registerTypes(const char* uri)
{
	// qInstallMessageHandler(myMessageOutput); //DEBUG
	
	Q_ASSERT(QLatin1String(uri) == QLatin1String("org.kde.plasma.private.twupdater"));

	qmlRegisterSingletonType<UpdaterBackend>(uri, 1, 0, "UpdaterBackend", [](QQmlEngine*, QJSEngine*) -> QObject* { return new UpdaterBackend; });
}
