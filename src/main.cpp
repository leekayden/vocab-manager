// Entry point. All application logic lives in app.cpp.
#include "app.h"

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine,
					int nCmdShow) {
	(void)hPrevInstance;
	(void)lpCmdLine;
	return Run(hInstance, nCmdShow);
}
