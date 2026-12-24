// What the application and the tests set up the same way.
#pragma once

class QQmlEngine;

void setupApplication();  // after QGuiApplication exists
void setupEngine(QQmlEngine& engine);
