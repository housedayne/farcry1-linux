////////////////////////////////////////////////////////////////////////////
//  Far Cry Linux port: game client launcher (replaces FARCRY/Main.cpp's
//  WinMain on Linux).
//
//  Layout, as for the dedicated server: <game folder>/bin64linux/farcry with
//  the engine modules (*.so) beside it. The launcher changes to the game
//  folder, loads crysystem.so, creates the system and the game, and runs the
//  game loop. As on Windows, the system is relaunched when the player
//  switches to another mod.
//
//  Usage: farcry [engine command line], e.g.
//    farcry -DEVMODE "r_Width 1920" "r_Height 1080"
//  The renderer is chosen with r_Driver: "Vulkan" (default) or "NULL".
////////////////////////////////////////////////////////////////////////////
#include <platform.h>
#include <ISystem.h>
#include <IGame.h>
#include <IConsole.h>
#include <ILog.h>
#include <IInput.h>
#include <IRenderer.h>
#include <IStreamEngine.h>
#include <CryLibrary.h>

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <string>

#define DLL_SYSTEM "crysystem.so"
#define DLL_GAME   "crygame.so"

namespace
{
const size_t kMaxCmdLine = 512;

// The engine module path is the executable's directory; the working
// directory becomes its parent (the game folder).
bool SetupFolders()
{
	char exePath[4096];
	if (!GetModuleFileName(NULL, exePath, sizeof(exePath)))
	{
		fprintf(stderr, "farcry: cannot find the executable's path\n");
		return false;
	}
	std::string exeDir(exePath);
	exeDir.erase(exeDir.rfind('/'));
	SetModulePath((exeDir + "/").c_str());
	const std::string gameDir = exeDir + "/..";
	if (chdir(gameDir.c_str()) != 0)
	{
		fprintf(stderr, "farcry: cannot change to the game folder %s: %s\n", gameDir.c_str(), strerror(errno));
		return false;
	}
	return true;
}

// Joins argv into one command line, quoting arguments that contain spaces,
// the way the engine expects it (Windows passes one string).
std::string JoinArgs(int argc, char** argv)
{
	std::string s;
	for (int i = 1; i < argc; ++i)
	{
		if (!s.empty())
			s += ' ';
		const bool quote = strchr(argv[i], ' ') != NULL;
		if (quote) s += '"';
		s += argv[i];
		if (quote) s += '"';
	}
	return s;
}

void ShowError(const char* text)
{
	fprintf(stderr, "Far Cry: %s\n", text);
}
}

int main(int argc, char** argv)
{
	signal(SIGPIPE, SIG_IGN);
	if (!SetupFolders())
		return 1;

	std::string cmdLine = JoinArgs(argc, argv);
	if (cmdLine.size() >= kMaxCmdLine)
	{
		ShowError("command line too long");
		return 1;
	}

	HMODULE hSystem = NULL;
	ISystem* pSystem = NULL;
	bool bRelaunch = false;
	int exitCode = 0;

	do
	{
		SSystemInitParams sip;
		sip.sLogFileName = "log.txt";
		strncpy(sip.szSystemCmdLine, cmdLine.c_str(), sizeof(sip.szSystemCmdLine) - 1);
		sip.pSystem = pSystem;   // non-null when relaunching

		if (!hSystem)
			hSystem = CryLoadLibrary(DLL_SYSTEM);
		if (!hSystem)
		{
			std::string msg = std::string("cannot load ") + DLL_SYSTEM + ": " + dlerror();
			ShowError(msg.c_str());
			return 1;
		}
		PFNCREATESYSTEMINTERFACE pfnCreateSystemInterface =
			(PFNCREATESYSTEMINTERFACE)CryGetProcAddress(hSystem, "CreateSystemInterface");
		if (!pfnCreateSystemInterface)
		{
			ShowError("crysystem.so has no CreateSystemInterface");
			return 1;
		}

		pSystem = pfnCreateSystemInterface(sip);
		if (!pSystem)
		{
			ShowError("CreateSystemInterface failed (see log.txt)");
			return 1;
		}
		pSystem->GetILog()->EnableVerbosity(true);

		{
			AutoSuspendTimeQuota suspender(pSystem->GetStreamEngine());
			pSystem->GetIConsole()->ShowConsole(false);
			pSystem->GetIConsole()->SetScrollMax(600 / 2);

			SGameInitParams ip;
			ip.sGameDLL = DLL_GAME;
			strncpy(ip.szGameCmdLine, cmdLine.c_str(), sizeof(ip.szGameCmdLine) - 1);
			if (!pSystem->CreateGame(ip))
			{
				ShowError("CreateGame failed (see log.txt)");
				pSystem->Release();
				return 1;
			}
		}

		if (IInput* pInput = pSystem->GetIInput())
		{
			pInput->ClearKeyState();
			pInput->SetMouseExclusive(true);
			pInput->SetKeyboardExclusive(true);
		}

		IGame* pGame = pSystem->GetIGame();
		bRelaunch = false;
		pGame->Run(bRelaunch);

		// Relaunching after a mod change passes the mod on the command line.
		cmdLine.clear();
		if (IGameMods* pMods = pGame->GetModsInterface())
		{
			const char* szMod = pMods->GetCurrentMod();
			if (szMod && szMod[0])
				cmdLine = std::string("-MOD:") + szMod;
		}
		pSystem->Relaunch(bRelaunch);
		if (!bRelaunch)
		{
			pSystem->Release();
			pSystem = NULL;
		}
	} while (bRelaunch);

	return exitCode;
}
