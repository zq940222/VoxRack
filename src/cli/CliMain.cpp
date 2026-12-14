#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include "cli/CliRunner.h"

#include <iostream>

#if JUCE_WINDOWS
 #include <fcntl.h>
 #include <io.h>
 #include <windows.h>
 #include <shellapi.h>
#endif

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::StringArray args;

   #if JUCE_WINDOWS
    SetConsoleCP (CP_UTF8);
    SetConsoleOutputCP (CP_UTF8);
    int wargc = 0;
    if (LPWSTR* wargv = CommandLineToArgvW (GetCommandLineW(), &wargc))
    {
        for (int i = 1; i < wargc; ++i)
            args.add (juce::String (wargv[i]));
        LocalFree (wargv);
    }
    else
    {
        for (int i = 1; i < argc; ++i)
            args.add (juce::String::fromUTF8 (argv[i]));
    }

    auto isMcpCommand = [&args]() -> bool
    {
        for (int i = 0; i < args.size(); ++i)
        {
            if (args[i] == "--storage-dir")
            {
                ++i;
                continue;
            }
            if (args[i].startsWith ("--storage-dir="))
                continue;
            return args[i].equalsIgnoreCase ("mcp");
        }
        return false;
    };

    if (isMcpCommand())
    {
        _setmode (_fileno (stdin), _O_BINARY);
        _setmode (_fileno (stdout), _O_BINARY);
    }
   #else
    for (int i = 1; i < argc; ++i)
        args.add (juce::String::fromUTF8 (argv[i]));
   #endif

    const juce::File selfExe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    const juce::File storageDir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                      .getChildFile ("VoxRack");

    return voxrack::runCli (args, storageDir, selfExe, std::cin, std::cout, std::cerr);
}
