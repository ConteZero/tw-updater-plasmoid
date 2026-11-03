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

#include <sys/types.h>
#include <signal.h>
#include <unistd.h>
#include "updaterBackend.h"
#include "zypperWrapper.h"
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QRegularExpressionMatch>
// #include <QDebug> //DEBUG
// #include <QTime> //DEBUG

// NOTE: zypper xml output has some serious limitations, the follwing code is full of hacks and workarounds and needs a huge refacoring

ZypperWrapper::ZypperWrapper(QObject *parent) : QObject(parent)
{
	processRunning = 0;
	resumeType = 0;
	autoResolveConflicts = false;
	autoAgreeLicenses = false;
	enableLogs = false;
	firstCheck = true;
	// initializeScreenDir();
	xmlstreamreader = new QXmlStreamReader();
    aliveTimer = new QTimer();
    connect(aliveTimer, SIGNAL(timeout()), this, SLOT(isSessionAlive()));
	aliveTimer->setInterval(60000);//1 min timer interval
	retrycheckTimer = new QTimer();
    connect(retrycheckTimer, SIGNAL(timeout()), this, SLOT(retryCheck()));
	retrycheckTimer->setInterval(60000);//1 min timer interval
	// qDebug() << "ZypperWrapper Start " << QTime::currentTime().toString() << Qt::endl;
}

ZypperWrapper::~ZypperWrapper()
{
	// qDebug() << "ZypperWrapper Stop " << QTime::currentTime().toString() << Qt::endl;
}

bool ZypperWrapper::isProcessRunning()
{
	if (processRunning > 0)
		return true;
	return false;
}

int ZypperWrapper::getNumpackages()
{
	return numpackages;
}

QString ZypperWrapper::getNotificationText(int type)
{
	if (type == 1) {
		return availableUpdatesText;
	} else if (type == 2) {
		return installCompletedText;
	} else if (type == 10) {
		return QStringLiteral("Checking for updates failed: network problems");
	} else if (type == 90) {
		return QStringLiteral("Directory '/run/screens' must have mode 777.");
	}
	return QStringLiteral("");
}

void ZypperWrapper::setInstallOptions(bool autoresolveConflicts, bool autoagreeLicenses, bool enableLogging)
{
	autoResolveConflicts = autoresolveConflicts;
	autoAgreeLicenses = autoagreeLicenses;
	enableLogs = enableLogging;
}

void ZypperWrapper::parseXmlUpdateList()
{
	if (xmlstreamreader->name() == QStringLiteral("install-summary")) {
		if (xmlstreamreader->attributes().hasAttribute("packages-to-change")) {
			numpackages = xmlstreamreader->attributes().value("packages-to-change").toInt();
		}
	}
	if (xmlstreamreader->name() == QStringLiteral("to-install")) {
		packageTo = 1;
	} else if (xmlstreamreader->name() == QStringLiteral("to-remove")) {
		packageTo = 2;
	} else if ((xmlstreamreader->name() == QStringLiteral("to-upgrade")) || (xmlstreamreader->name() == QStringLiteral("to-upgrade-change-arch"))) {
		packageTo = 3;
	} else if ((xmlstreamreader->name() == QStringLiteral("to-downgrade")) || (xmlstreamreader->name() == QStringLiteral("to-downgrade-change-arch"))) {
		packageTo = 4;
	} else if ((xmlstreamreader->name() == QStringLiteral("to-reinstall")) || (xmlstreamreader->name() == QStringLiteral("to-change-arch")) || (xmlstreamreader->name() == QStringLiteral("to-change-vendor"))) {
		packageTo = 5;
	}
	if (xmlstreamreader->name() == QStringLiteral("solvable")) {
		int packageType = 0;
		if (xmlstreamreader->attributes().hasAttribute("type")) {
			if (xmlstreamreader->attributes().value("type") == QStringLiteral("package")) {
				packageType = 1;
			} else if (xmlstreamreader->attributes().value("type") == QStringLiteral("product")) {
				packageType = 2;
				//TODO: add message for product upgrade
			}
		}
		QString attName = QStringLiteral("");
		QString attEditionOld = QStringLiteral("");
		QString attEdition = QStringLiteral("");
		QString attSummary = QStringLiteral("");
		if (xmlstreamreader->attributes().hasAttribute("name")) {
			attName = xmlstreamreader->attributes().value("name").toString();
		}
		if (xmlstreamreader->attributes().hasAttribute("edition-old")) {
			attEditionOld = xmlstreamreader->attributes().value("edition-old").toString();
		}
		if (xmlstreamreader->attributes().hasAttribute("edition")) {
			attEdition = xmlstreamreader->attributes().value("edition").toString();
		}
		if (xmlstreamreader->attributes().hasAttribute("summary")) {
			attSummary = xmlstreamreader->attributes().value("summary").toString();
		}
		if (packageType == 1) {
			updatesList << QVariant::fromValue(
									QVariantList{
										packageTo,
										attName,
										attEditionOld,
										attEdition,
										attSummary
									}
								);
		}
	}
}

void ZypperWrapper::parseXmlInput()
{
	if (xmlstreamreader->name() == QStringLiteral("prompt")) {
		if (xmlstreamreader->attributes().hasAttribute("id")) {
			promptId = xmlstreamreader->attributes().value("id").toString();
			promptOptList.clear();
			promptOptList << promptId;
			xmlstreamreader->readNextStartElement();
			QString promptText = QStringLiteral("");
			if ((parseStep > 0) && (promptId != QStringLiteral("0")) && !xmlmessageList.isEmpty()) {//License Agreement
				promptText = promptText + xmlmessageList.last() + QStringLiteral("\n");
			}
			if (xmlstreamreader->name() == QStringLiteral("description")) {
				promptText = promptText + xmlstreamreader->readElementText() + QStringLiteral("\n");
				xmlstreamreader->readNextStartElement();
			}
			if (xmlstreamreader->name() == QStringLiteral("text")) {
				promptText = promptText + xmlstreamreader->readElementText();
				xmlstreamreader->readNextStartElement();
			}
			promptOptList << promptText;
			QString attValue = QStringLiteral("");
			QString attDesc = QStringLiteral("");
			while (xmlstreamreader->name() == QStringLiteral("option")) {
				if (!xmlstreamreader->isEndElement()) {
					if (xmlstreamreader->attributes().hasAttribute("value")) {
						attValue = xmlstreamreader->attributes().value("value").toString();
					}
					promptOptList << attValue;
					inputValues << attValue;
					if (xmlstreamreader->attributes().hasAttribute("desc")) {
						if (xmlstreamreader->attributes().value("desc") != QStringLiteral("")) {
							attDesc = xmlstreamreader->attributes().value("desc").toString();
						} else {
							attDesc = attValue;
						}
					}
					promptOptList << attDesc;
				}
				xmlstreamreader->readNextStartElement();
			}
		}
	}
}

void ZypperWrapper::checkUpdatesOutput()
{
	aliveTimer->start();
	promptId = QStringLiteral("");
	inputValues.clear();
	QByteArray output = wrapperProcess->readAllStandardOutput();
	xmlstream.append(output);
	if (xmlstream.trimmed().endsWith("</prompt>") || xmlstream.trimmed().endsWith("</exitcode>")) {
		xmlstreamprompt = true;
	}
	if (parsingSummary) {
		summarystream.append(output);
		searchUpdatesText();
	} else {
		xmlstreamreader->addData(output);
	}
	if (xmlstreamprompt) {
		qDebug() << "ZypperWrapper checkUpdatesOutput xmlstreamprompt " << QTime::currentTime().toString() << Qt::endl;
		while (!xmlstreamreader->atEnd()/* && !xmlstreamreader->hasError()*/) {
			if (xmlstreamreader->isStartElement()) {
				parseXmlUpdateList();
				if (xmlstreamreader->name() == QStringLiteral("message")) {
					if (xmlstreamreader->attributes().hasAttribute("type")) {
// 						if ((xmlstreamreader->attributes().value("type") == "error") || (xmlstreamreader->attributes().value("type") == "warning")) {
						if (xmlstreamreader->attributes().value("type") == QStringLiteral("error")) {
							QString errmess = xmlstreamreader->readElementText();
							xmlmessageErrorList << errmess;
							updatesList << QVariant::fromValue(
									QVariantList{
										100,
										QStringLiteral(""),
										QStringLiteral(""),
										QStringLiteral(""),
										errmess
									}
								);
						} else {
							xmlmessageList << xmlstreamreader->readElementText();
						}
					}
				}
				parseXmlInput();
			}
			xmlstreamreader->readNextStartElement();
		}
	}
	if (promptId != QStringLiteral("")) {
		if (promptId == QStringLiteral("0")) {
			if (parseStep > 0) {//Auto-accept
				parsingSummary = false;
				promptInputWrite(QStringLiteral(""));
				// qDebug() << "ZypperWrapper promptInputWrite 1 " << QTime::currentTime().toString() << " '" << QStringLiteral("") << "'" << Qt::endl;
			} else {//Show summary
				parsingSummary = true;
				xmlstreamprompt = false;
				parseStep = 1;
				promptInputWrite(inputValues.last());
				// qDebug() << "ZypperWrapper promptInputWrite 2 " << QTime::currentTime().toString() << " '" << inputValues.last() << "'" << Qt::endl;
			}
		} else if (promptId != QStringLiteral("")) {
			promptInputWrite(QStringLiteral(""));
			// qDebug() << "ZypperWrapper promptInputWrite 3 " << QTime::currentTime().toString() << " '" << QStringLiteral("") << "'" << Qt::endl;
			numerrorpromptcheck++;
		}
		promptOptList.clear();
	}
	if (xmlstream.trimmed().endsWith("</exitcode>")) {
		// qDebug() << "ZypperWrapper checkUpdatesOutput </exitcode> " << QTime::currentTime().toString() << Qt::endl;
		QRegularExpression reexcode(QStringLiteral("<exitcode>(.*?)<\\/exitcode>"));
		// QRegularExpressionMatch matchexcode = reexcode.match(xmlstream);
		// QRegularExpressionMatch matchexcode = reexcode.match(QString::fromRawData(xmlstream.data(), xmlstream.size());
		// QRegularExpressionMatch matchexcode = reexcode.match(QString::fromUtf8(xmlstream.data(), xmlstream.size()));
		QRegularExpressionMatch matchexcode = reexcode.match(QString::fromUtf8(xmlstream));
		xmlexitcode = matchexcode.captured(1);
		if (firstCheck && (xmlexitcode != QStringLiteral("0"))) {
			retrycheckTimer->start();
		} else if ((xmlexitcode == QStringLiteral("106")) && (numpackages == 0) && (numerrorpromptcheck == 0)) {//ZYPPER_EXIT_INF_REPOS_SKIPPED
			Q_EMIT ZypperWrapper::headerMessageWrapper(getNotificationText(10));
			Q_EMIT operationAbortedWrapper(10);
		} else {
			if (numpackages == 0) {
				if (xmlmessageList.size() > 0) Q_EMIT headerMessageWrapper(xmlmessageList.last());
			} else {
				Q_EMIT ZypperWrapper::headerMessageWrapper(availableUpdatesText);
			}
			Q_EMIT ZypperWrapper::checkCompletedWrapper(false);
		}
		firstCheck = false;
		checkProcessFinished();
	}
}

void ZypperWrapper::checkUpdatesFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
	Q_UNUSED(exitCode);
	Q_UNUSED(exitStatus);
	// qDebug() << "checkUpdatesFinished " << QTime::currentTime().toString() << " " << QString::number(exitCode) << " " << exitStatus;
	processRunning = 0;
}

// void ZypperWrapper::handleScreenPermissionError()
// {
// 	QString errorOutput = QString::fromUtf8(wrapperProcess->readAllStandardError());
// 
// 	// Checks whether the error relates to permissions for the screen directory
// 	if (errorOutput.contains(QStringLiteral("/run/screens")) || 
// 		errorOutput.contains(QStringLiteral("must have mode"))) 
// 	{
// 		// 1. Terminate the process (sh/tail -f) to prevent it from remaining hung indefinitely
// 		wrapperProcess->kill(); 
// 
// 		// 2. Handle the error notification for the user,
// 		// for example by setting a state variable or emitting a custom signal
// 		// e.g., emit errorDetected(QStringLiteral("Error with permissions for /run/screens"));
// 	}
// }

void ZypperWrapper::checkUpdatesError(QProcess::ProcessError error)
{
	Q_UNUSED(error);
	// qDebug() << "checkUpdatesError " << QTime::currentTime().toString() << " " << error;
	processRunning = 0;
}

void ZypperWrapper::checkUpdatesStart(bool checked)
{
	// qDebug() << "checkUpdatesStart " << QTime::currentTime().toString();
	if (!checked && (QFile::exists(QStringLiteral("/tmp/twupdater/twupdater-check-xml-out")) || QFile::exists(QStringLiteral("/tmp/twupdater/twupdater-xml-out")))) {
		if (QFile::exists(QStringLiteral("/tmp/twupdater/twupdater-check-xml-out"))) {
			resumeType = 1;
		} else {
			resumeType = 2;
		}
		QProcess *checkresumeProcess = new QProcess();
		// checkresumeProcess->setProcessEnvironment(createScreenEnvironment());
		connect(checkresumeProcess, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(tryResumeFinished(int, QProcess::ExitStatus)), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
		connect(checkresumeProcess, SIGNAL(errorOccurred(QProcess::ProcessError)), this, SLOT(tryResumeError(QProcess::ProcessError)), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
		QStringList arguments;
		// checkresumeProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("screen -list | grep \"\\.twupdater-zypper-dup[[:space:]]\""));
		checkresumeProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("screen -list"));
	} else {
		resetVars();
		processRunning = 1;
		aliveTimer->start();
		wrapperProcess = new QProcess();
		wrapperProcess->setChildProcessModifier([]() {
			::setpgid(0, 0);
		});
		// wrapperProcess->setProcessEnvironment(createScreenEnvironment());
		wrapperProcess->setProcessChannelMode(QProcess::MergedChannels);
		connect(wrapperProcess, SIGNAL(readyRead()), this, SLOT(checkUpdatesOutput()), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
		connect(wrapperProcess, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(checkUpdatesFinished(int, QProcess::ExitStatus)), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
		// connect(wrapperProcess, &QProcess::readyReadStandardError, this, &ZypperWrapper::handleScreenPermissionError, (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
		// connect(wrapperProcess, SIGNAL(readyReadStandardError()), this, SLOT(handleScreenPermissionError()), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
		connect(wrapperProcess, SIGNAL(errorOccurred(QProcess::ProcessError)), this, SLOT(checkUpdatesError(QProcess::ProcessError)), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
		QStringList arguments;
		if (resumeType == 1 ) {
			resumeType = 0;
			wrapperProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("tail -f -n +1 /tmp/twupdater/twupdater-check-xml-out"));
		} else {
			QString zipperparams = QStringLiteral("");
			if (enableLogs) {
				zipperparams = zipperparams + QStringLiteral(" logs");
			} else {
				zipperparams = zipperparams + QStringLiteral(" 0");
			}
			wrapperProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("mkdir -p /tmp/twupdater && touch /tmp/twupdater/twupdater-check-xml-out && screen -d -m -S twupdater-zypper-dup pkexec /usr/bin/zypper-dup-wrapper check") + zipperparams + QStringLiteral(" && tail -f -n +1 /tmp/twupdater/twupdater-check-xml-out"));
		}
	}
}

void ZypperWrapper::tryResumeFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
// 	Q_UNUSED(exitCode);
	Q_UNUSED(exitStatus);
	// qDebug() << "tryResumeFinished " << QTime::currentTime().toString() << " " << QString::number(exitCode) << " " << exitStatus;
	
	// retrieve the pointer to the process that has just finished
	QProcess *checkresumeProcess = qobject_cast<QProcess*>(sender());
	if (!checkresumeProcess) {
		Q_EMIT operationAbortedWrapper(-1);
		resumeType = 0;
		return;
	}

	QString stdOutput = QString::fromLocal8Bit(checkresumeProcess->readAllStandardOutput());
	QString stdError = QString::fromLocal8Bit(checkresumeProcess->readAllStandardError());
	// qDebug() << "tryResumeFinished stdOutput: " << stdOutput;
	// qDebug() << "tryResumeFinished stdError: " << stdError;
	
	bool screenPermissionError = stdOutput.contains(QStringLiteral("must have mode")) || stdError.contains(QStringLiteral("must have mode"));

	if (screenPermissionError || exitCode > 1) {
		if (resumeType == 1) {
			QFile::remove(QStringLiteral("/tmp/twupdater/twupdater-check-xml-out"));
		} else {
			QFile::remove(QStringLiteral("/tmp/twupdater/twupdater-xml-out"));
		}
		resumeType = 0;

		// Q_EMIT ZypperWrapper::headerMessageWrapper(getNotificationText(90));
		Q_EMIT ZypperWrapper::headerMessageWrapper(stdOutput + QStringLiteral("") + stdError);
		// Q_EMIT operationAbortedWrapper(currentOp);
		if (screenPermissionError) {
			Q_EMIT operationAbortedWrapper(90);
		} else {
			Q_EMIT operationAbortedWrapper(-1);
		}

		return;
	}
    
	bool sessionFound = stdOutput.contains(QStringLiteral(".twupdater-zypper-dup"));

	// if (exitCode == 0) {//screen session found
	if (sessionFound) {
		if (resumeType == 1) {
			checkUpdatesStart(true);
		} else {
			installUpdatesStart();
		}
	} else if (exitCode == 1) {//screen session not found
	// } else {//screen session not found
		if (resumeType == 1) {
			QFile::remove(QStringLiteral("/tmp/twupdater/twupdater-check-xml-out"));
		} else {
			QFile::remove(QStringLiteral("/tmp/twupdater/twupdater-xml-out"));
		}
		resumeType = 0;
		checkUpdatesStart(true);
	} else {//error
		Q_EMIT operationAbortedWrapper(-1);
		resumeType = 0;
	}
}

void ZypperWrapper::tryResumeError(QProcess::ProcessError error)
{
	Q_UNUSED(error);
	// qDebug() << "tryResumeError " << QTime::currentTime().toString() << " " << error;
	Q_EMIT operationAbortedWrapper(-1);
	resumeType = 0;
}

void ZypperWrapper::retryCheck()
{
	// qDebug() << "retryCheck " << QTime::currentTime().toString();
	retrycheckTimer->stop();
	checkUpdatesStart(false);
}

void ZypperWrapper::isSessionAlive()
{
	// qDebug() << "isSessionAlive " << QTime::currentTime().toString();
	QProcess *checksessionProcess = new QProcess();
	// checksessionProcess->setProcessEnvironment(createScreenEnvironment());
	connect(checksessionProcess, SIGNAL(finished(int, QProcess::ExitStatus)), checksessionProcess, SLOT(deleteLater()));
	connect(checksessionProcess, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(isSessionAliveFinished(int, QProcess::ExitStatus)), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
	QStringList arguments;
	// checksessionProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("screen -list | grep \"\\.twupdater-zypper-dup[[:space:]]\""));
	checksessionProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("screen -list"));
}

void ZypperWrapper::isSessionAliveFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
// 	Q_UNUSED(exitCode);
	Q_UNUSED(exitStatus);
	// qDebug() << "isSessionAliveFinished " << QTime::currentTime().toString() << " " << QString::number(exitCode) << " " << exitStatus;
	
	// retrieve the pointer to the process that has just finished
	QProcess *checksessionProcess = qobject_cast<QProcess*>(sender());
	if (!checksessionProcess) {
		aliveTimer->stop();
		return;
	}

	QString stdOutput = QString::fromLocal8Bit(checksessionProcess->readAllStandardOutput());
	QString stdError = QString::fromLocal8Bit(checksessionProcess->readAllStandardError());
	// qDebug() << "isSessionAliveFinished stdOutput: " << stdOutput;
	// qDebug() << "isSessionAliveFinished stdError: " << stdError;
	
	bool screenPermissionError = stdOutput.contains(QStringLiteral("must have mode")) || stdError.contains(QStringLiteral("must have mode"));
	
	if (screenPermissionError || exitCode > 1) {
		aliveTimer->stop();

		// int currentOp = (processRunning > 0) ? processRunning : 1; 
		if (processRunning == 1) {
			checkProcessFinished();
		} else if (processRunning == 2) {
			installProcessFinished();
		}

		// Q_EMIT ZypperWrapper::headerMessageWrapper(getNotificationText(90));
		Q_EMIT ZypperWrapper::headerMessageWrapper(stdOutput + QStringLiteral("") + stdError);
		// Q_EMIT operationAbortedWrapper(currentOp);
		if (screenPermissionError) {
			Q_EMIT operationAbortedWrapper(90);
		} else {
			Q_EMIT operationAbortedWrapper(-1);
		}

		return;
	}
    
	bool sessionFound = stdOutput.contains(QStringLiteral(".twupdater-zypper-dup"));
	
	// if (exitCode == 0) {//screen session found
	if (sessionFound) {
		//TODO: add counter, if session do not send data for long time show button to resume screen session in konsole
	// } else if (exitCode == 1) {//screen session not found
	} else {//screen session not found
		if (processRunning == 1) {
			checkProcessFinished();
			Q_EMIT operationAbortedWrapper(1);
		} else if (processRunning == 2) {
			installProcessFinished();
			Q_EMIT operationAbortedWrapper(2);
		} else {
			aliveTimer->stop();
		}
	}
}

void ZypperWrapper::checkProcessFinished()
{
	//TODO: control PID detached process
// 	wrapperProcess->terminate();
	qint64 pid = wrapperProcess->processId();
	if (pid > 0) {
		// By sending a kill signal to a negative PID (e.g., -pid), Linux kills the shell
		// AND all of its child processes (including the orphaned 'tail -f')
		::kill(-pid, SIGKILL);
	}
	
	wrapperProcess->kill();
	wrapperProcess->waitForFinished(500);
    
	aliveTimer->stop();
	
	QFile::remove(QStringLiteral("/tmp/twupdater/twupdater-check-xml-out"));
}

void ZypperWrapper::promptInputWrite(const QString inputStr)
{
// 	wrapperProcess->write(QString(inputStr + QString("\n")).toLatin1());
// 	wrapperProcess->write(QString(inputStr + QString("\n")).toUtf8());
	// QString inputStrTmp = QStringLiteral(" ''") + inputStr + QStringLiteral("''"); //DEBUG
	// qDebug() << "ZypperWrapper promptInputWrite " << QTime::currentTime().toString() << inputStrTmp << Qt::endl;
	// qDebug() << "ZypperWrapper promptInputWrite " << QTime::currentTime().toString() << " ''" << inputStr << "''" << Qt::endl;
	QProcess *writeProcess = new QProcess();
	// writeProcess->setProcessEnvironment(createScreenEnvironment());
	QStringList arguments;
	// QString sendtoscreen = QStringLiteral("screen -S twupdater-zypper-dup -p 0 -X stuff \"") + inputStr + QStringLiteral("^M\"");
	// writeProcess->startDetached(sendtoscreen);
	// writeProcess->startDetached(QStringLiteral("/usr/bin/screen"), arguments << QStringLiteral("-S") << QStringLiteral("twupdater-zypper-dup") << QStringLiteral("-p") << QStringLiteral("0") << QStringLiteral("-X") << QStringLiteral("stuff") << QStringLiteral("\"") + inputStr + QStringLiteral("^M\""));
	// QString lastArg = QStringLiteral("\"") + inputStr + QStringLiteral("^M\"");
	// writeProcess->startDetached(QStringLiteral("/usr/bin/screen"), arguments << QStringLiteral("-S") << QStringLiteral("twupdater-zypper-dup") << QStringLiteral("-p") << QStringLiteral("0") << QStringLiteral("-X") << QStringLiteral("stuff") << lastArg);
	// writeProcess->startDetached(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("screen -S twupdater-zypper-dup -p 0 -X stuff \"^M\""));
	writeProcess->startDetached(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("screen -S twupdater-zypper-dup -p 0 -X stuff \"") + inputStr + QStringLiteral("^M\""));
	// writeProcess->startDetached(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("echo \"") + inputStr + QStringLiteral("\" > /tmp/twupdater/twcmd"));
	// writeProcess->startDetached(QStringLiteral("/usr/bin/screen"), arguments << QStringLiteral("-S") << QStringLiteral("twupdater-zypper-dup") << QStringLiteral("-p") << QStringLiteral("0") << QStringLiteral("-X") << QStringLiteral("stuff") << QStringLiteral("\"^M\""));
	
 //    command = "cmd /C start \"\" cmd /K cd /d \"" + (m_editor->absPath()) + "\"";
 //    QProcess process;
 //    QStringList arguments = QProcess::splitCommand(command);
 //    if (arguments.isEmpty())
 //        return;
 //    process.setProgram(arguments.takeFirst());
 //    process.setArgument(arguments);
 //    process.startDetached();
}

void ZypperWrapper::searchUpdatesText()
{
	// qDebug() << "searchUpdatesText " << QTime::currentTime().toString();
	if (summarystream.trimmed().endsWith("</prompt>")) {
		QStringList summarypart = QString::fromUtf8(summarystream).split(QStringLiteral("<prompt"));
		QStringList summarypart0 = summarypart.at(0).split(QStringLiteral("\n"));
		QRegularExpression re(QStringLiteral("^\\d.*"));
		QRegularExpressionMatch match;
		for (int i = summarypart0.count()-1; i >= 0; i--) {
			match = re.match(summarypart0.at(i));
			if (match.hasMatch()) {
				availableUpdatesText = summarypart0.at(i);
				break;
			}
		}
		xmlstreamreader->addData(QStringLiteral("<prompt") + summarypart.at(1));
	}
}

// void ZypperWrapper::initializeScreenDir()
// {
// 	// 1. Determine the runtime directory in a deterministic manner
// 	// QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
// 	QString runtimeDir = QDir::tempPath();
// 	// if (runtimeDir.isEmpty()) {
// 	// 	runtimeDir = QDir::tempPath();
// 	// }
// 	m_screenDir = runtimeDir + QStringLiteral("/.screen-tw-updater");
// 
// 	// 2. Ensure that the actual directory exists
// 	QDir dir;
// 	if (!dir.exists(m_screenDir)) {
// 		dir.mkpath(m_screenDir);
// 		QFile::setPermissions(m_screenDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
// 		// QFile::setPermissions(m_screenDir, QFileDevice::ReadUser | QFileDevice::WriteUser | QFileDevice::ExeUser);
// 		// QFile::setPermissions(m_screenDir, QFileDevice::ReadUser | QFileDevice::WriteUser  | QFileDevice::ExeUser | QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther);
// 	}
// 
// 	// 3. Create the symlink in /tmp, including the username for multi-user security
// 	QString username = QString::fromUtf8(qgetenv("USER"));
// 	if (username.isEmpty()) {
// 		username = QString::fromUtf8(qgetenv("LOGNAME"));
// 	}
// 	if (username.isEmpty()) {
// 		username = QStringLiteral("user");
// 	}
// 
// 	m_symlinkPath = QDir::tempPath() + QStringLiteral("/tw-updater-screen-") + username;
// 
// 	// Safely update the symlink when the plasmoid starts
// 	QFile::remove(m_symlinkPath);
// 	QFile::link(m_screenDir, m_symlinkPath);
// }

// QProcessEnvironment ZypperWrapper::createScreenEnvironment() const
// {
// 	QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
// 	env.insert(QStringLiteral("SCREENDIR"), m_screenDir);
// 	return env;
// }

void ZypperWrapper::installUpdatesOutput()
{
	// qDebug() << "installUpdatesOutput " << QTime::currentTime().toString();
	bool skipPrompt = false;
	aliveTimer->start();
	promptId = QStringLiteral("");
	inputValues.clear();
	QByteArray output = wrapperProcess->readAllStandardOutput();
	xmlstream.append(output);
	if (xmlstream.trimmed().endsWith("</prompt>") || xmlstream.trimmed().endsWith("</exitcode>")) {
		xmlstreamprompt = true;
	} else if (resumeType > 0) {
		skipPrompt = true;
	}
	if (resumeType > 0) {
		if (xmlstream.contains("<download url=")) {
			parseStep = 1;
			xmlstreamprompt = true;
		}
	}
	if (parsingSummary) {
		summarystream.append(output);
		searchUpdatesText();
	} else {
		xmlstreamreader->addData(output);
	}

	if (xmlstreamprompt) {
		while (!xmlstreamreader->atEnd()/* && !xmlstreamreader->hasError()*/) {
			if (xmlstreamreader->isStartElement()) {
				parseXmlUpdateList();
				if (resumeType > 0) {
					resumeType = 0;
					Q_EMIT ZypperWrapper::installResumedWrapper(numpackages);
				}
				if (xmlstreamreader->name() == QStringLiteral("message")) {
					if (xmlstreamreader->attributes().hasAttribute("type")) {
// 						if ((xmlstreamreader->attributes().value("type") == "error") || (xmlstreamreader->attributes().value("type") == "warning")) {
						if (xmlstreamreader->attributes().value("type") == QStringLiteral("error")) {
							QString errmess = xmlstreamreader->readElementText();
							xmlmessageErrorList << errmess;
							updatesList << QVariant::fromValue(
									QVariantList{
										100,
										QStringLiteral(""),
										QStringLiteral(""),
										QStringLiteral(""),
										errmess
									}
								);
						} else {
							xmlmessageList << xmlstreamreader->readElementText();
						}
					}
					//TODO: use a differnt method for message type detection
					if ((parseStep == 1) && !xmlmessageList.last().contains(QStringLiteral("\n")) && xmlmessageList.last().contains(QStringLiteral("), "))) {
						QVariantList message;
						QStringList messpart = xmlmessageList.last().split(QStringLiteral("), "));
						QStringList messpart0 = messpart.at(0).split(QStringLiteral(" ("));
						QStringList messpart0nl = messpart0.at(0).split(QStringLiteral(" "));
						QString messtmp = QStringLiteral("(") + messpart0.at(1) + QStringLiteral("), ") + messpart.at(1);
						message << QStringLiteral("m1");
						message << messpart0nl.last();
						// message << QStringLiteral("(") + messpart0.at(1) + QStringLiteral("), ") + messpart.at(1);
						message << messtmp;
						Q_EMIT installMessageWrapper(message);
					} else if (parseStep >= 1) {
						xmlmessageInstallCompletedList << xmlmessageList.last();
						installCompletedText.append(QStringLiteral("<table><tr><td>") + xmlmessageList.last() + QStringLiteral("</td></tr></table>"));
					}
				}
				if ((parseStep == 1) && (xmlstreamreader->name() == QStringLiteral("download"))) {
					QString downloadPerc = QStringLiteral("");
					QString downloadRate = QStringLiteral("");
					QString downloadDone = QStringLiteral("");
					if (xmlstreamreader->attributes().hasAttribute("percent")) {
						downloadPerc = xmlstreamreader->attributes().value("percent").toString();
					}
					if (xmlstreamreader->attributes().hasAttribute("rate")) {
						downloadRate = xmlstreamreader->attributes().value("rate").toString();
					}
					if (xmlstreamreader->attributes().hasAttribute("done")) {
						downloadDone = xmlstreamreader->attributes().value("done").toString();
					}
					QVariantList download;
					download << QStringLiteral("d");
					download << downloadPerc;
					download << downloadRate;
					download << downloadDone;
					Q_EMIT installMessageWrapper(download);
				}
				if ((parseStep >= 1) && (xmlstreamreader->name() == QStringLiteral("progress"))) {
					QString progressName = QStringLiteral("");
					QString progressValue = QStringLiteral("");
					QString progressDone = QStringLiteral("");
					if (xmlstreamreader->attributes().hasAttribute("name")) {
						progressName = xmlstreamreader->attributes().value("name").toString();
					}
					if (xmlstreamreader->attributes().hasAttribute("value")) {
						progressValue = xmlstreamreader->attributes().value("value").toString();
					}
					if (xmlstreamreader->attributes().hasAttribute("done")) {
						progressDone = xmlstreamreader->attributes().value("done").toString();
					}
					QVariantList progress;
					progress << QStringLiteral("p");
					progress << progressName;
					progress << progressValue;
					progress << progressDone;
					Q_EMIT installMessageWrapper(progress);
					if (progressDone == QStringLiteral("1")) {
						xmlmessageInstallCompletedList.clear();
						installCompletedText.clear();
					}
				}
				if (!skipPrompt) {
					parseXmlInput();
				}
			}
			xmlstreamreader->readNextStartElement();
		}
	}
	if (promptId != QStringLiteral("")) {
		if (!parsingSummary && (promptId == QStringLiteral("0")) && (parseStep == 0)) {//start install prompt
				parsingSummary = true;
				xmlstreamprompt = false;
				parseStep = 1;
				promptInputWrite(inputValues.last());
		} else if (!parsingSummary && (promptId == QStringLiteral("0")) && (parseStep > 0)) {//notifications at the end of install process
			installCompletedText.clear();
			promptInputWrite(QStringLiteral(""));//auto-accept default value (do not show)
		} else {
			if ((promptId == QStringLiteral("10")) || (promptId == QStringLiteral("1"))) xmlmessageList.clear();//clear license message and conflicts
			if ((promptId != QStringLiteral("0")) && (parseStep == 0)) {
				xmlstreamprompt = false;
			} else if (parsingSummary && (promptId == QStringLiteral("0")) && (parseStep > 0)) {
				xmlmessageErrorList.clear();
				xmlmessageList.clear();
				parsingSummary = false;
				Q_EMIT ZypperWrapper::headerMessageWrapper(availableUpdatesText);
				Q_EMIT ZypperWrapper::checkCompletedWrapper(true);
			}
			Q_EMIT ZypperWrapper::installPromptWrapper(promptOptList);
		}
		promptOptList.clear();
	}
	if (xmlstream.trimmed().endsWith("</exitcode>")) {
		QRegularExpression reexcode(QStringLiteral("<exitcode>(.*?)<\\/exitcode>"));
		// QRegularExpressionMatch matchexcode = reexcode.match(xmlstream);
		// QRegularExpressionMatch matchexcode = reexcode.match(QString::fromUtf8(xmlstream.data(), xmlstream.size()));
		QRegularExpressionMatch matchexcode = reexcode.match(QString::fromUtf8(xmlstream));
		xmlexitcode = matchexcode.captured(1);
		QRegularExpression re(QStringLiteral("<progress id=\"(.*)\" name=\"[(]([0-9]*)[\\/]\\2[)](.*)\" done=\"1\"[\\/]>"));//match (xxx/xxx) pattern
		// QRegularExpressionMatch match = re.match(xmlstream);
		// QRegularExpressionMatch match = re.match(QString::fromUtf8(xmlstream.data(), xmlstream.size()));
		QRegularExpressionMatch match = re.match(QString::fromUtf8(xmlstream));
		if (match.hasMatch() || (xmlexitcode == QStringLiteral("0"))) {//Install completed
			QVariantList messageseparator;
			messageseparator << QStringLiteral("m2");
			messageseparator << QStringLiteral("\n\n\n");
			Q_EMIT installMessageWrapper(messageseparator);
			QVariantList message;
			QStringListIterator messerrlistIterator(xmlmessageErrorList);
			while (messerrlistIterator.hasNext()) {//NOTE: not necessary?
				message << QStringLiteral("m2");
				QString messagestr = messerrlistIterator.next();
				message << messagestr;
				Q_EMIT installMessageWrapper(message);
				message.clear();
			}
			QStringListIterator messlistIterator(xmlmessageInstallCompletedList);
			while (messlistIterator.hasNext()) {
				message << QStringLiteral("m2");
				QString messagestr = messlistIterator.next();
				message << messagestr;
				Q_EMIT installMessageWrapper(message);
				message.clear();
			}
			Q_EMIT installMessageWrapper(messageseparator);
			Q_EMIT ZypperWrapper::installCompletedWrapper();
		} else {
			if (xmlmessageList.isEmpty()) {//user abort, no confirm (start or license)
				Q_EMIT operationAbortedWrapper(0);
			} else {//abort install
				QVariantList message;
				QStringListIterator messerrlistIterator(xmlmessageErrorList);
				while (messerrlistIterator.hasNext()) {
					message << QStringLiteral("m2");
					QString messagestr = messerrlistIterator.next();
					message << messagestr;
					Q_EMIT installMessageWrapper(message);
					message.clear();
				}
				QStringListIterator messlistIterator(xmlmessageList);
				while (messlistIterator.hasNext()) {
					message << QStringLiteral("m2");
					QString messagestr = messlistIterator.next();
					message << messagestr;
					Q_EMIT installMessageWrapper(message);
					message.clear();
				}
				Q_EMIT operationAbortedWrapper(2);
			}
		}
		installProcessFinished();
	}
}

void ZypperWrapper::installUpdatesFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
	Q_UNUSED(exitCode);
	Q_UNUSED(exitStatus);
	// qDebug() << "installUpdatesFinished " << QTime::currentTime().toString() << " " << QString::number(exitCode) << " " << exitStatus;
	processRunning = 0;
}

void ZypperWrapper::installUpdatesError(QProcess::ProcessError error)
{
	Q_UNUSED(error);
	// qDebug() << "installUpdatesError " << QTime::currentTime().toString() << " " << error;
	processRunning = 0;
}

void ZypperWrapper::installUpdatesStart()
{
	// qDebug() << "installUpdatesStart " << QTime::currentTime().toString();
	resetVars();
	processRunning = 2;
	aliveTimer->start();
	wrapperProcess = new QProcess();
	wrapperProcess->setChildProcessModifier([]() {
		::setpgid(0, 0);
	});
	// wrapperProcess->setProcessEnvironment(createScreenEnvironment());
    connect(wrapperProcess, SIGNAL(readyRead()), this, SLOT(installUpdatesOutput()), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
    connect(wrapperProcess, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(installUpdatesFinished(int, QProcess::ExitStatus)), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
	connect(wrapperProcess, SIGNAL(errorOccurred(QProcess::ProcessError)), this, SLOT(installUpdatesError(QProcess::ProcessError)), (Qt::ConnectionType)(Qt::UniqueConnection | Qt::DirectConnection));
	QStringList arguments;
	if (resumeType == 2) {
// 		xmlstreamprompt = true;
		wrapperProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("tail -f -n +1 /tmp/twupdater/twupdater-xml-out"));
	} else {
		QString zipperparams = QStringLiteral("");
		if (autoResolveConflicts) {
			zipperparams = zipperparams + QStringLiteral(" autoresolve");
		} else {
			zipperparams = zipperparams + QStringLiteral(" 0");
		}
		if (autoAgreeLicenses) {
			zipperparams = zipperparams + QStringLiteral(" autolicense");
		} else {
			zipperparams = zipperparams + QStringLiteral(" 0");
		}
		if (enableLogs) {
			zipperparams = zipperparams + QStringLiteral(" logs");
		} else {
			zipperparams = zipperparams + QStringLiteral(" 0");
		}
		wrapperProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("mkdir -p /tmp/twupdater && touch /tmp/twupdater/twupdater-xml-out && screen -d -m -S twupdater-zypper-dup pkexec /usr/bin/zypper-dup-wrapper install") + zipperparams + QStringLiteral(" && tail -f -n +1 /tmp/twupdater/twupdater-xml-out"));
		// wrapperProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("mkdir -p /tmp/twupdater && rm -f /tmp/twupdater/twcmd && mkfifo /tmp/twupdater/twcmd && chmod 666 /tmp/twupdater/twcmd && touch /tmp/twupdater/twupdater-xml-out && screen -d -m -S twupdater-zypper-dup pkexec /usr/bin/zypper-dup-wrapper install") + zipperparams + QStringLiteral(" < /tmp/twupdater/twcmd && tail -f -n +1 /tmp/twupdater/twupdater-xml-out"));
		// wrapperProcess->start(QStringLiteral("/usr/bin/sh"), arguments << QStringLiteral("-c") << QStringLiteral("mkdir -p /tmp/twupdater && rm -f /tmp/twupdater/twcmd && mkfifo /tmp/twupdater/twcmd && chmod 666 /tmp/twupdater/twcmd && touch /tmp/twupdater/twupdater-xml-out && screen -d -m -S twupdater-zypper-dup /usr/bin/sh -c 'pkexec /usr/bin/zypper-dup-wrapper install") + zipperparams + QStringLiteral(" < /tmp/twupdater/twcmd' && tail -f -n +1 /tmp/twupdater/twupdater-xml-out"));
	}
}

void ZypperWrapper::installProcessFinished()
{
	//TODO: control PID detached process
// 	wrapperProcess->terminate();
	qint64 pid = wrapperProcess->processId();
	if (pid > 0) {
		// By sending a kill signal to a negative PID (e.g., -pid), Linux kills the shell
		// AND all of its child processes (including the orphaned 'tail -f')
		::kill(-pid, SIGKILL);
	}
	
	wrapperProcess->kill();
	wrapperProcess->waitForFinished(500);
    
	aliveTimer->stop();
	QFile::remove(QStringLiteral("/tmp/twupdater/twupdater-xml-out"));
}

void ZypperWrapper::resetVars()
{
	parsingSummary = false;
	availableUpdatesText.clear();
	installCompletedText.clear();
	packageTo = 0;
	numpackages = 0;
	numerrorpromptcheck = 0;
	xmlstreamprompt = false;
	parseStep = 0;
	xmlexitcode = QStringLiteral("-1");
	xmlmessageList.clear();
	xmlmessageErrorList.clear();
	xmlmessageInstallCompletedList.clear();
	promptOptList.clear();
	xmlstream.clear();
	summarystream.clear();
	xmlstreamreader->clear();
	updatesList.clear();
}
