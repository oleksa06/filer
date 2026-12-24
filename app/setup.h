// What the application and the tests set up the same way.
#pragma once

class QQmlEngine;

void setupSurface();      // before QGuiApplication exists
void setupApplication();  // after QGuiApplication exists
void setupEngine(QQmlEngine& engine);
