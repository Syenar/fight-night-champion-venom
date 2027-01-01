#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <emmintrin.h>
#include <filesystem>
#include <fstream>
#include <shellapi.h>
#include <shobjidl.h>
#ifdef VENOM_STATIC_TEST
#include <shlobj.h>  // DROPFILES for the drop regression
#endif
#include <string>
#include <thread>
#include <vector>
namespace fs = std::filesystem;
constexpr UINT LogMessage = WM_APP + 1, BuildDoneMessage = WM_APP + 2;
constexpr int ReviewCommandId = 300, BuildCommandId = 301, LoadInputsId = 302,
              RememberInputsId = 303, ResumeBuildId = 304, OpenOutputId = 305, AdvancedId = 306;
enum FieldIndex
{
    SdkField,
    RetailField,
    UpdateField,
    DlcField,
    Clang23Field,
    Clang22Field,
    PythonField,
    OutputField,
    AptOverrideField,
    CmakeField,
    NinjaField,
    PowerShellField,
    JobsField,
    InstallField,
    PreviousOutputField
};
struct Field
{
    const wchar_t *key;
    const wchar_t *label;
    bool folder;
    bool hasBrowseButton;
    const wchar_t *initial;
};
const Field fields[] = {
    {L"sdk-checkout", L"Source builds only: SDK checkout", true, true, L""},
    {L"game-data-root", L"Owned retail game folder (default.xex)", true, true, L""},
    {L"update-data-root", L"Exact TU2 folder (default.xexp)", true, true, L""},
    {L"dlc-title-root", L"Owned DLC title 45410915 folder", true, true, L""},
    {L"clang23", L"Source builds only: LLVM 23.1.4 clang++.exe", false, true, L""},
    {L"clang22", L"Source builds only: LLVM 22.1.8 clang++.exe", false, true, L""},
    {L"python", L"Python python.exe (backend checks features)", false, true, L""},
    {L"output", L"Private output (fresh folder; choose explicitly)", true, true, L""},
    {L"apt-tools-root", L"APT tools override (blank = bundled tools)", true, true, L""},
    {L"cmake", L"Source builds only: CMake", false, true, L""},
    {L"ninja", L"Source builds only: Ninja", false, true, L""},
    {L"powershell", L"PowerShell 7 executable or PATH command", false, true, L"pwsh"},
    {L"jobs", L"Parallel compiler jobs", false, false, L"2"},
    {L"install-root", L"Install folder override (blank = output/installed)", true, true, L""},
    {L"previous-output", L"Previous Venom output (optional)", true, true, L""}};
constexpr int FieldCount = sizeof(fields) / sizeof(fields[0]);
HWND mainWindow, fieldInputs[FieldCount], fieldLabels[FieldCount], browseButtons[FieldCount],
    introductionLabel, progressLog, statusLabel, reviewButton, buildButton, loadButton, rememberBox,
    resumeBox, openButton, advancedButton;
HFONT uiFont;
bool running = false, simpleMode = true, simpleStarted = false;
fs::path packageRoot, activeOutput;
std::wstring windowText(HWND controlHandle)
{
    int textLength = GetWindowTextLengthW(controlHandle);
    std::wstring result(textLength + 1, L'\0');
    GetWindowTextW(controlHandle, result.data(), textLength + 1);
    result.resize(textLength);
    return result;
}
std::wstring quoteArgument(const std::wstring &argument)
{
    // MS CRT argument quoting, including trailing backslashes. No shell is used.
    std::wstring quoted = L"\"";
    size_t backslashCount = 0;
    for (wchar_t character : argument)
    {
        if (character == L'\\')
        {
            ++backslashCount;
            continue;
        }
        quoted.append(character == L'\"' ? backslashCount * 2 + 1 : backslashCount, L'\\');
        backslashCount = 0;
        quoted += character;
    }
    quoted.append(backslashCount * 2, L'\\');
    return quoted + L"\"";
}
std::wstring makeCommandLine(const std::vector<std::wstring> &arguments)
{
    std::wstring commandLine;
    for (const auto &argument : arguments)
    {
        if (!commandLine.empty())
        {
            commandLine += L' ';
        }
        commandLine += quoteArgument(argument);
    }
    return commandLine;
}
// v0.1.12: several owned inputs (a game image, the TU2 package, DLC files or zips, folders) share
// the simple-mode game field, separated by '|', a character Windows paths cannot contain.
std::vector<std::wstring> splitInputs(const std::wstring &text)
{
    std::vector<std::wstring> inputs;
    size_t start = 0;
    while (start <= text.size())
    {
        size_t end = text.find(L'|', start);
        if (end == std::wstring::npos) end = text.size();
        auto item = text.substr(start, end - start);
        const auto first = item.find_first_not_of(L" \t\"");
        const auto last = item.find_last_not_of(L" \t\"");
        item = first == std::wstring::npos ? L"" : item.substr(first, last - first + 1);
        if (!item.empty() && std::find(inputs.begin(), inputs.end(), item) == inputs.end())
            inputs.push_back(item);
        start = end + 1;
    }
    return inputs;
}
std::wstring joinInputs(const std::vector<std::wstring> &inputs)
{
    std::wstring text;
    for (const auto &item : inputs)
        text += (text.empty() ? L"" : L" | ") + item;
    return text;
}
// Paths given on the command line (files or folders dropped onto VenomInstaller.exe in Explorer).
std::vector<std::wstring> launchInputs(int argumentCount, wchar_t **arguments)
{
    std::vector<std::wstring> inputs;
    if (argumentCount < 2 || std::wstring(arguments[1]).rfind(L"--", 0) == 0) return inputs;
    for (int index = 1; index < argumentCount; ++index)
        if (arguments[index][0]) inputs.push_back(arguments[index]);
    return inputs;
}
bool requestCheck = false, checkRun = false;
// The plain-words list of what the player needs, shown above the file field.
const wchar_t *const WhatYouNeed =
    L"What you need (your own copies): 1. Fight Night Champion for Xbox 360: the disc image (.iso, "
    L"USA/Europe) or its extracted folder. 2. Title Update 2: the file TU_12K228L_000000C000000.00000000000G3 "
    L"(or a zip or folder with it). 3. The 12 DLC packs (package files or the zips they came in): Fight Night "
    L"Legends Pack, All Champion Mode Boxers, Heavyweight Andre Bishop, Channel-Wide Presell Order, Boxer "
    L"Experience Point Pack 10000 XP and 25000 XP, and the Gold boosts Conditioning, Endurance, Reflex, Speed, "
    L"Strength and Toughness. Put them in one folder and choose it, or drop them here.";
// "CHECKLIST {json}" from the backend, shown as one line: Game, TU2 and DLC n/12 with missing packs.
std::wstring checklistText(const std::wstring &line)
{
    auto flag = [&](const wchar_t *key) {
        const auto at = line.find(key);
        return at != std::wstring::npos && line.compare(at + wcslen(key), 4, L"true") == 0;
    };
    auto number = [&](const wchar_t *key) {
        const auto at = line.find(key);
        return at == std::wstring::npos ? 0 : _wtoi(line.c_str() + at + wcslen(key));
    };
    std::wstring missing;
    const auto list = line.find(L"\"missing\": [");
    if (list != std::wstring::npos)
    {
        const auto end = line.find(L']', list);
        missing = line.substr(list + 12, end == std::wstring::npos ? std::wstring::npos : end - list - 12);
        missing.erase(std::remove(missing.begin(), missing.end(), L'"'), missing.end());
    }
    auto text = std::wstring(L"Game: ") + (flag(L"\"game\": ") ? L"found" : L"MISSING") +
                L"     TU2: " + (flag(L"\"tu2\": ") ? L"found" : L"MISSING") + L"     DLC: " +
                std::to_wstring(number(L"\"dlc\": ")) + L" of " + std::to_wstring(number(L"\"dlcTotal\": "));
    if (!missing.empty()) text += L" (missing or different: " + missing + L")";
    return text;
}
HWND checklistLabel;
std::wstring logTail;
std::wstring decodeUtf8(const std::string &bytes)
{
    if (bytes.empty())
    {
        return {};
    }
    int characterCount =
        MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring result(characterCount, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), result.data(), characterCount);
    return result;
}
// Everything shown in the window is also written to Venom Builds\\logs, so a failure can be reported.
fs::path setupLog;
void writeSetupLog(const std::wstring &text)
{
    if (setupLog.empty() || text.empty()) return;
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), bytes.data(), size, nullptr, nullptr);
    std::ofstream(setupLog, std::ios::binary | std::ios::app) << bytes;
}
void postLog(const std::wstring &text)
{
    writeSetupLog(text);
    auto message = new std::wstring(text);
    if (!PostMessageW(mainWindow, LogMessage, 0, (LPARAM)message))
    {
        delete message;
    }
}
void appendLog(const std::wstring &message)
{
    if (GetWindowTextLengthW(progressLog) > 220000)
    {
        SendMessageW(progressLog, EM_SETSEL, 0, 60000);
        SendMessageW(progressLog, EM_REPLACESEL, FALSE,
                     (LPARAM)L"[Older display text trimmed; full logs remain in output.]\r\n");
    }
    SendMessageW(progressLog, EM_SETSEL, -1, -1);
    SendMessageW(progressLog, EM_REPLACESEL, FALSE, (LPARAM)message.c_str());
    SendMessageW(progressLog, EM_SCROLLCARET, 0, 0);
}
std::wstring selectPath(bool folder, const wchar_t *title)
{
    IFileDialog *dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
    {
        return {};
    }
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR |
                       (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    dialog->SetTitle(title);
    std::wstring selectedPath;
    if (SUCCEEDED(dialog->Show(mainWindow)))
    {
        IShellItem *item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)))
        {
            PWSTR fileSystemPath = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &fileSystemPath)))
            {
                selectedPath = fileSystemPath;
                CoTaskMemFree(fileSystemPath);
            }
            item->Release();
        }
    }
    dialog->Release();
    return selectedPath;
}
bool hasReparsePoint(fs::path candidate)
{
    for (; !candidate.empty();)
    {
        DWORD attributes = GetFileAttributesW(candidate.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        {
            return true;
        }
        auto parent = candidate.parent_path();
        if (parent == candidate)
        {
            break;
        }
        candidate = parent;
    }
    return false;
}
bool isSameOrInside(const fs::path &candidate, const fs::path &parent)
{
    auto candidatePart = candidate.begin();
    for (auto parentPart = parent.begin(); parentPart != parent.end();
         ++candidatePart, ++parentPart)
    {
        if (candidatePart == candidate.end() ||
            _wcsicmp(candidatePart->c_str(), parentPart->c_str()))
        {
            return false;
        }
    }
    return true;
}
std::vector<std::wstring> collectInputs()
{
    std::vector<std::wstring> inputValues;
    for (auto inputHandle : fieldInputs)
    {
        inputValues.push_back(windowText(inputHandle));
    }
    return inputValues;
}
std::vector<std::wstring> makePipelineArguments(const std::vector<std::wstring> &inputValues,
                                                bool resume)
{
    std::vector<std::wstring> arguments = {
        inputValues[PythonField], L"-u", L"-B",
        (packageRoot / L"native/installer/Build-Install-Venom.py").wstring()};
    for (int fieldIndex = 0; fieldIndex < FieldCount; ++fieldIndex)
    {
        if (fieldIndex == PythonField || inputValues[fieldIndex].empty())
        {
            continue;
        }
        arguments.push_back(L"--" + std::wstring(fields[fieldIndex].key));
        arguments.push_back(inputValues[fieldIndex]);
    }
    if (resume)
    {
        arguments.push_back(L"--resume");
    }
    return arguments;
}
bool validateInputs(const std::vector<std::wstring> &inputValues, bool resume, std::wstring &error)
{
    for (int fieldIndex = 0; fieldIndex < FieldCount; ++fieldIndex)
    {
        // Blank source-build fields mean: use the ready-made parts of this release.
        const bool sourceOnly = fieldIndex == SdkField || fieldIndex == Clang23Field ||
                                fieldIndex == Clang22Field || fieldIndex == CmakeField ||
                                fieldIndex == NinjaField;
        if (inputValues[fieldIndex].empty() && fieldIndex != AptOverrideField &&
            fieldIndex != InstallField && fieldIndex != PreviousOutputField &&
            !(sourceOnly && inputValues[SdkField].empty()))
        {
            error = L"Select or enter: " + std::wstring(fields[fieldIndex].label);
            return false;
        }
        if (inputValues[fieldIndex].find_first_of(L"\r\n") != std::wstring::npos)
        {
            error = L"Inputs cannot contain newlines.";
            return false;
        }
    }
    if (inputValues[JobsField].size() > 4 ||
        inputValues[JobsField].find_first_not_of(L"0123456789") != std::wstring::npos ||
        std::stoul(inputValues[JobsField]) == 0)
    {
        error = L"Jobs must be a positive integer (1 to 9999).";
        return false;
    }
    for (int fieldIndex : {SdkField, RetailField, UpdateField, DlcField, Clang23Field, Clang22Field,
                           PythonField, AptOverrideField, PreviousOutputField})
    {
        if (inputValues[fieldIndex].empty())
        {
            continue;
        }
        fs::path inputPath(inputValues[fieldIndex]);
        if (!inputPath.is_absolute() ||
            (fields[fieldIndex].folder ? !fs::is_directory(inputPath)
                                       : !fs::is_regular_file(inputPath)))
        {
            error = L"Select an existing absolute path: " + std::wstring(fields[fieldIndex].label);
            return false;
        }
    }
    fs::path outputPath(inputValues[OutputField]);
    if (!outputPath.is_absolute() || outputPath == outputPath.root_path())
    {
        error = L"Select an absolute private output below a drive root.";
        return false;
    }
    outputPath = outputPath.lexically_normal();
    if (hasReparsePoint(outputPath))
    {
        error = L"Private output must not use a junction or symbolic link.";
        return false;
    }
    if (!inputValues[InstallField].empty())
    {
        fs::path installPath(inputValues[InstallField]);
        if (!installPath.is_absolute() ||
            !isSameOrInside(installPath.lexically_normal(), outputPath) ||
            installPath.lexically_normal() == outputPath || hasReparsePoint(installPath))
        {
            error = L"Install override must be an absolute child folder within private output.";
            return false;
        }
    }
    for (int fieldIndex : {SdkField, RetailField, UpdateField, DlcField, AptOverrideField})
    {
        if (inputValues[fieldIndex].empty())
        {
            continue;
        }
        auto inputPath = fs::weakly_canonical(inputValues[fieldIndex]);
        if (isSameOrInside(outputPath, inputPath) || isSameOrInside(inputPath, outputPath))
        {
            error = L"Private output must be outside every read-only input.";
            return false;
        }
    }
    auto sourceRoot = fs::weakly_canonical(packageRoot);
    if (isSameOrInside(outputPath, sourceRoot) || isSameOrInside(sourceRoot, outputPath))
    {
        error = L"Private output must be outside the extracted source package.";
        return false;
    }
    if (fs::weakly_canonical(inputValues[RetailField]) ==
        fs::weakly_canonical(inputValues[UpdateField]))
    {
        error = L"Retail and TU2 folders must be distinct.";
        return false;
    }
    if (fs::exists(outputPath) && !resume)
    {
        error = L"Output already exists. Choose a fresh folder, or explicitly enable Resume for an "
                L"earlier pipeline run.";
        return false;
    }
    if (resume && !fs::is_regular_file(outputPath / L"pipeline-inputs.json"))
    {
        error = L"Resume requires the original pipeline-inputs.json in this output.";
        return false;
    }
    if (!fs::is_regular_file(packageRoot / L"native/installer/Build-Install-Venom.py"))
    {
        error = L"Source payload missing. Keep VenomInstaller.exe beside the native folder.";
        return false;
    }
    return true;
}
#include "native_ui_self_test.h"
std::thread ownedBuildThread;

void saveInputs(const fs::path &outputPath, const std::vector<std::wstring> &inputValues)
{
    if (!fs::is_regular_file(outputPath / L"pipeline-inputs.json") || hasReparsePoint(outputPath))
    {
        return;
    }
    auto settingsPath = outputPath / L"installer-ui-inputs.ini";
    if (hasReparsePoint(settingsPath))
    {
        return;
    }
    // A UTF-16 BOM makes Windows preserve international path names in the INI file.
    HANDLE file = CreateFileW(settingsPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        const unsigned char bom[] = {0xff, 0xfe};
        DWORD bytesWritten = 0;
        WriteFile(file, bom, 2, &bytesWritten, nullptr);
        CloseHandle(file);
    }
    for (int fieldIndex = 0; fieldIndex < FieldCount; ++fieldIndex)
    {
        if (!WritePrivateProfileStringW(L"Inputs", fields[fieldIndex].key,
                                        inputValues[fieldIndex].c_str(), settingsPath.c_str()))
        {
            postLog(L"[Could not remember an input inside selected output.]\r\n");
        }
    }
}
void loadInputs()
{
    auto directory =
        selectPath(true, L"Choose previous private output with installer-ui-inputs.ini");
    if (directory.empty())
    {
        return;
    }
    auto settingsPath = fs::path(directory) / L"installer-ui-inputs.ini";
    if (!fs::is_regular_file(settingsPath))
    {
        MessageBoxW(mainWindow, L"No remembered installer inputs in this folder.", L"Load inputs",
                    MB_OK);
        return;
    }
    for (int fieldIndex = 0; fieldIndex < FieldCount; ++fieldIndex)
    {
        wchar_t value[32768];
        GetPrivateProfileStringW(L"Inputs", fields[fieldIndex].key, fields[fieldIndex].initial,
                                 value, 32768, settingsPath.c_str());
        SetWindowTextW(fieldInputs[fieldIndex], value);
    }
    SetWindowTextW(fieldInputs[OutputField], directory.c_str());
    SendMessageW(resumeBox, BM_SETCHECK, BST_UNCHECKED, 0);
    SetWindowTextW(statusLabel,
                   L"Inputs loaded. Review paths; explicitly select Resume to reuse this output.");
}
struct Tail
{
    fs::path logPath;
    unsigned long long offset = 0;
};
void updateLogTails(const fs::path &outputPath, std::vector<Tail> &tails)
{
    // Bounded exact log directories; do not walk owned media or output recursively.
    for (auto directory : {outputPath / L"logs", outputPath / L"sdk/logs",
                           outputPath / L"title/logs", outputPath / L"content-tool/logs"})
    {
        std::error_code filesystemError;
        if (!fs::is_directory(directory, filesystemError))
        {
            continue;
        }
        for (fs::directory_iterator entry(directory, filesystemError), endIterator;
             entry != endIterator && !filesystemError; entry.increment(filesystemError))
        {
            if (!entry->is_regular_file(filesystemError) || entry->path().extension() != L".log")
            {
                continue;
            }
            auto logPath = entry->path();
            if (std::none_of(tails.begin(), tails.end(),
                             [&](const Tail &logTail) { return logTail.logPath == logPath; }))
            {
                tails.push_back({logPath, 0});
            }
        }
    }
    for (auto &logTail : tails)
    {
        std::error_code filesystemError;
        auto size = fs::file_size(logTail.logPath, filesystemError);
        if (filesystemError || size <= logTail.offset)
        {
            continue;
        }
        std::ifstream stream(logTail.logPath, std::ios::binary);
        if (!stream)
        {
            continue;
        }
        stream.seekg(logTail.offset);
        char buffer[16384];
        stream.read(buffer, sizeof(buffer));
        auto bytesRead = stream.gcount();
        if (bytesRead > 0)
        {
            logTail.offset += (unsigned long long)bytesRead;
            postLog(L"\r\n[" + logTail.logPath.filename().wstring() + L"]\r\n" +
                    decodeUtf8(std::string(buffer, (size_t)bytesRead)));
        }
    }
}
HANDLE createOwnedBuildJob()
{
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job)
    {
        throw std::runtime_error("Cannot create installer-owned build job");
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
    {
        CloseHandle(job);
        throw std::runtime_error("Cannot contain installer-owned build processes");
    }
    return job;
}

fs::path systemPowerShell()
{
    wchar_t windows[32768]{};
    const UINT size = GetSystemWindowsDirectoryW(windows, 32768);
    if (!size || size >= 32768) return {};
    return fs::path(windows) / L"System32/WindowsPowerShell/v1.0/powershell.exe";
}

std::wstring powerShellLiteral(const std::wstring &value)
{
    std::wstring out = L"'";
    for (wchar_t character : value)
    {
        out += character;
        if (character == L'\'') out += character;
    }
    return out + L"'";
}

std::vector<std::wstring> makeQuickArguments(const std::vector<std::wstring> &values)
{
    const auto installer = packageRoot / L"native/installer";
    const auto systemShell = systemPowerShell();
    if (!systemShell.empty() && fs::path(values[PythonField]) == systemShell)
    {
        std::ifstream script(installer / L"Quick-Python.ps1", std::ios::binary);
        if (!script) throw std::runtime_error("The portable Python setup script is missing.");
        const std::string body{std::istreambuf_iterator<char>(script), {}};
        if (body.empty() || body.size() > 16000)
            throw std::runtime_error("The portable Python setup script is incomplete.");
        return {values[PythonField], L"-NoProfile", L"-NonInteractive", L"-Command",
                L"& {\r\n" + decodeUtf8(body) + L"\r\n} -InstallerDirectory " +
                powerShellLiteral(installer.wstring()) + L" -GameFolder " +
                powerShellLiteral(joinInputs(splitInputs(values[RetailField]))) + L" -Output " +
                powerShellLiteral(values[OutputField]) +
                (checkRun ? L" -CheckOnly" : L"")};
    }
    std::vector<std::wstring> arguments{values[PythonField], L"-u", L"-B",
                                        (installer / L"Quick-Install-Venom.py").wstring()};
    for (const auto &input : splitInputs(values[RetailField]))
    {
        arguments.push_back(L"--game-folder");
        arguments.push_back(input);
    }
    arguments.push_back(L"--output");
    arguments.push_back(values[OutputField]);
    // checkRun, not requestCheck: this runs on the worker thread, after requestCheck was reset.
    if (checkRun) arguments.push_back(L"--check");
    return arguments;
}

void runPipeline(std::vector<std::wstring> inputValues, bool resume, bool remember, bool quick)
{
    lastChildPid.store(0);
    lastChildCode.store(STILL_ACTIVE);
    lastChildExited.store(false);
    lastOwnedJobDrained.store(false);
    lastMonitorFailed.store(false);
    lastJobAssigned.store(false);
    DWORD resultCode = ERROR_GEN_FAILURE;
    DWORD childExitCode = STILL_ACTIVE;
    HANDLE buildJob = nullptr;
    bool childAssignedToJob = false;
    HANDLE readPipe = nullptr, writePipe = nullptr, nullInput = INVALID_HANDLE_VALUE;
    PROCESS_INFORMATION process{};
    try
    {
        buildJob = createOwnedBuildJob();
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        if (!CreatePipe(&readPipe, &writePipe, &security, 0) ||
            !SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0))
        {
            throw std::runtime_error("Cannot create progress pipe");
        }
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdOutput = writePipe;
        startup.StartupInfo.hStdError = writePipe;
        nullInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                OPEN_EXISTING, 0, nullptr);
        if (nullInput == INVALID_HANDLE_VALUE)
        {
            throw std::runtime_error("Cannot open a noninteractive process input");
        }
        startup.StartupInfo.hStdInput = nullInput;
        SIZE_T attributeBytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
        std::vector<unsigned char> attributes(attributeBytes);
        startup.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attributes.data();
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeBytes))
        {
            throw std::runtime_error("Cannot initialize process attributes");
        }
        HANDLE handles[] = {writePipe, nullInput};
        if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0,
                                       PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles),
                                       nullptr, nullptr))
        {
            DeleteProcThreadAttributeList(startup.lpAttributeList);
            throw std::runtime_error("Cannot restrict inherited handles");
        }
        auto arguments = quick ? makeQuickArguments(inputValues)
                               : makePipelineArguments(inputValues, resume);
        auto commandLine = makeCommandLine(arguments);
        auto environment = selfTestChildEnvironment();
        BOOL created = CreateProcessW(
            inputValues[PythonField].c_str(), commandLine.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT |
                (uiSelfTest ? CREATE_UNICODE_ENVIRONMENT : 0),
            environment.empty() ? nullptr : environment.data(), packageRoot.c_str(),
            &startup.StartupInfo, &process);
        DWORD createError = GetLastError();
        DeleteProcThreadAttributeList(startup.lpAttributeList);
        CloseHandle(nullInput);
        nullInput = INVALID_HANDLE_VALUE;
        CloseHandle(writePipe);
        writePipe = nullptr;
        if (!created)
        {
            resultCode = createError;
            throw std::runtime_error("Cannot start selected Python executable");
        }
        lastChildPid.store(process.dwProcessId);
        if (!AssignProcessToJobObject(buildJob, process.hProcess))
        {
            throw std::runtime_error("Cannot assign suspended Python to installer-owned job");
        }
        childAssignedToJob = true;
        lastJobAssigned.store(true);
        if (ResumeThread(process.hThread) == static_cast<DWORD>(-1))
        {
            throw std::runtime_error("Cannot resume installer-owned Python process");
        }
        CloseHandle(process.hThread);
        process.hThread = nullptr;
        fs::path outputPath(inputValues[OutputField]);
        std::vector<Tail> tails;
        bool saved = false;
        unsigned tick = 0;
        for (;;)
        {
            if (selfTestCancelRequested.load())
            {
                throw std::runtime_error("Native UI self-test cancelled its owned build");
            }
            DWORD available = 0;
            if (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available)
            {
                char buffer[8192];
                DWORD bytesRead = 0;
                if (ReadFile(readPipe, buffer, std::min<DWORD>(available, sizeof(buffer)),
                             &bytesRead, nullptr) &&
                    bytesRead)
                {
                    postLog(decodeUtf8(std::string(buffer, bytesRead)));
                }
            }
            if (remember && !saved && fs::is_regular_file(outputPath / L"pipeline-inputs.json"))
            {
                saveInputs(outputPath, inputValues);
                saved = true;
                postLog(L"\r\n[Inputs remembered inside selected private output.]\r\n");
            }
            if (++tick % 10 == 0)
            {
                updateLogTails(outputPath, tails);
            }
            DWORD waitStatus = WaitForSingleObject(process.hProcess, 100);
            if (waitStatus == WAIT_FAILED)
            {
                throw std::runtime_error("Cannot monitor installer-owned Python process");
            }
            if (waitStatus == WAIT_OBJECT_0)
            {
                if (!GetExitCodeProcess(process.hProcess, &childExitCode))
                {
                    throw std::runtime_error("Cannot read installer-owned Python exit code");
                }
                resultCode = childExitCode;
                break;
            }
        }
        for (;;)
        {
            DWORD available = 0;
            if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) || !available)
            {
                break;
            }
            char buffer[8192];
            DWORD bytesRead = 0;
            if (!ReadFile(readPipe, buffer, std::min<DWORD>(available, sizeof(buffer)), &bytesRead,
                          nullptr) ||
                !bytesRead)
            {
                break;
            }
            postLog(decodeUtf8(std::string(buffer, bytesRead)));
        }
        updateLogTails(outputPath, tails);
        postLog(L"\r\n[Pipeline process exit code: " + std::to_wstring(resultCode) + L"]\r\n");
        // v0.1.9: an existing install in Venom Builds is updated (or verified/repaired) in place;
        // Quick-Install-Venom.py then writes .venom-maintenance/<output name>.json instead.
        const auto maintenanceRecord =
            outputPath.parent_path() / L".venom-maintenance" / (outputPath.filename().wstring() + L".json");
        if (resultCode == 0 && checkRun)
        {
            // v0.1.28: a check of the chosen files installs nothing, so there is no receipt to expect.
            postLog(L"[Your files were checked. Nothing was installed yet.]\r\n");
        }
        else if (resultCode == 0 && !fs::is_regular_file(outputPath / L"build-install-receipt.json") &&
            fs::is_regular_file(maintenanceRecord))
        {
            postLog(L"[Existing Venom install updated/verified in place; see the report above and "
                    L".venom-maintenance in Venom Builds. No game launched.]\r\n");
        }
        else if (resultCode == 0)
        {
            if (!fs::is_regular_file(outputPath / L"build-install-receipt.json"))
            {
                resultCode = ERROR_INVALID_DATA;
                postLog(L"[Exit 0 lacked required receipt; completion unverified.]\r\n");
            }
            else
            {
                postLog(L"[Build/install finished; review build-install-receipt.json. Runtime, DLC "
                        L"playability and release acceptance require separate verification. No "
                        L"game launched.]\r\n");
            }
        }
        else
        {
            postLog(L"[Build/install failed. Preserve output and inspect logs. Incomplete stages "
                    L"are not overwritten.]\r\n");
        }
    }
    catch (const std::exception &error)
    {
        lastMonitorFailed.store(true);
        resultCode = ERROR_GEN_FAILURE;
        postLog(L"\r\n[Installer error: " + decodeUtf8(error.what()) + L"; Windows error " +
                std::to_wstring(GetLastError()) + L"]\r\n");
        if (process.hProcess && WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT)
        {
            // Only this installer's owned process tree is stopped. Unrelated games and builds
            // are never located or controlled by name.
            if (childAssignedToJob)
            {
                TerminateJobObject(buildJob, ERROR_GEN_FAILURE);
                CloseHandle(buildJob);
                buildJob = nullptr;
            }
            else
            {
                // The child is still suspended and has never executed or spawned descendants.
                TerminateProcess(process.hProcess, ERROR_GEN_FAILURE);
            }
            WaitForSingleObject(process.hProcess, uiSelfTest ? 5000 : INFINITE);
            GetExitCodeProcess(process.hProcess, &childExitCode);
            postLog(L"[Installer-owned build stopped after monitoring failure; incomplete output "
                    L"is preserved.]\r\n");
        }
    }
    if (buildJob)
    {
        if (uiSelfTest)
        {
            lastOwnedJobDrained.store(drainSelfTestJob(buildJob));
            if (!lastOwnedJobDrained.load())
            {
                resultCode = ERROR_TIMEOUT;
            }
        }
        CloseHandle(buildJob);
    }
    lastChildCode.store(childExitCode);
    if (process.hProcess)
    {
        lastChildExited.store(WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0);
    }
    if (process.hProcess)
    {
        CloseHandle(process.hProcess);
    }
    if (process.hThread)
    {
        CloseHandle(process.hThread);
    }
    if (readPipe)
    {
        CloseHandle(readPipe);
    }
    if (writePipe)
    {
        CloseHandle(writePipe);
    }
    if (nullInput != INVALID_HANDLE_VALUE)
    {
        CloseHandle(nullInput);
    }
    PostMessageW(mainWindow, BuildDoneMessage, resultCode, 0);
}
void setInputsEnabled(bool enabled)
{
    for (int fieldIndex = 0; fieldIndex < FieldCount; ++fieldIndex)
    {
        EnableWindow(fieldInputs[fieldIndex], enabled);
        if (browseButtons[fieldIndex])
        {
            EnableWindow(browseButtons[fieldIndex], enabled);
        }
    }
    for (HWND controlHandle : {reviewButton, buildButton, loadButton, rememberBox, resumeBox, advancedButton})
    {
        EnableWindow(controlHandle, enabled);
    }
}
void reviewAndStart(bool build)
{
    if (running)
    {
        return;
    }
    try
    {
        auto inputValues = collectInputs();
        bool resume = SendMessageW(resumeBox, BM_GETCHECK, 0, 0) == BST_CHECKED;
        std::wstring error;
        if (!validateInputs(inputValues, resume, error))
        {
            if (uiSelfTest)
            {
                throw std::runtime_error(strictUtf8(error));
            }
            MessageBoxW(mainWindow, error.c_str(), L"Review inputs", MB_OK | MB_ICONWARNING);
            return;
        }
        auto message =
            L"Read-only inputs: retail game, exact TU2, owned DLC, SDK and tools.\r\nPrivate "
            L"output: " +
            inputValues[OutputField] +
            L"\r\n\r\nThe backend verifies exact hashes and locked sources, builds locally and "
            L"installs without launching. Logs and receipts remain in output.\r\n\r\nExact command "
            L"(direct Python invocation, no shell):\r\n" +
            makeCommandLine(makePipelineArguments(inputValues, resume)) + L"\r\n\r\n" +
            (build ? L"Start this build/install now?" : L"Use Build and install when ready.");
        bool confirmed =
            uiSelfTest ? selfTestConfirmation(build, inputValues, resume)
                       : MessageBoxW(mainWindow, message.c_str(),
                                     build ? L"Confirm build and install" : L"Review exact command",
                                     MB_ICONINFORMATION | (build ? MB_OKCANCEL : MB_OK)) == IDOK;
        if (!confirmed || !build)
        {
            return;
        }
        activeOutput = inputValues[OutputField];
        running = true;
        setInputsEnabled(false);
        SetWindowTextW(statusLabel, L"Build/install running. Stage output and compiler logs appear "
                                    L"below. The game will not launch.");
        appendLog(L"\r\n[Starting selected Python and pinned build/install pipeline.]\r\n");
        ownedBuildThread = std::thread(runPipeline, inputValues, resume,
                                       SendMessageW(rememberBox, BM_GETCHECK, 0, 0) == BST_CHECKED, false);
    }
    catch (const std::exception &error)
    {
        running = false;
        setInputsEnabled(true);
        if (uiSelfTest)
        {
            uiSelfTest->failure = error.what();
        }
        else
        {
            MessageBoxW(mainWindow, decodeUtf8(error.what()).c_str(), L"Input error",
                        MB_OK | MB_ICONERROR);
        }
    }
}
fs::path findInstalledPython()
{
    wchar_t buffer[32768];
    const DWORD count = SearchPathW(nullptr, L"python.exe", nullptr, 32768, buffer, nullptr);
    if (count && count < 32768)
    {
        fs::path path(buffer);
        auto text = path.wstring();
        std::transform(text.begin(), text.end(), text.begin(), [](wchar_t ch) { return towlower(ch); });
        if (text.find(L"windowsapps") == std::wstring::npos && fs::is_regular_file(path))
            return path;
    }
    const DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, 32768);
    if (!size || size >= 32768) return {};
    const auto base = fs::path(buffer) / L"Programs/Python";
    std::error_code error;
    for (const auto &child : fs::directory_iterator(base, error))
    {
        const auto exe = child.path() / L"python.exe";
        if (fs::is_regular_file(exe, error)) return exe;
    }
    return {};
}
void startQuickInstall()
{
    if (running) return;
    try
    {
        auto values = collectInputs();
        const auto inputs = splitInputs(values[RetailField]);
        bool found = !inputs.empty();
        for (const auto &input : inputs)
        {
            std::error_code error;
            const fs::path item(input);
            if (!item.is_absolute() || !fs::exists(item, error)) found = false;
        }
        if (!found)
        {
            SetWindowTextW(statusLabel, L"Choose the folder with your game files, or drop your game ISO, "
                                        L"TU2 file and DLC files onto this window.");
            SetFocus(browseButtons[RetailField]);
            return;
        }
        auto interpreter = values[PythonField].empty() ? systemPowerShell() : fs::path(values[PythonField]);
        if (values[PythonField].empty() && !fs::is_regular_file(interpreter))
            interpreter = findInstalledPython();
        if (interpreter.empty() || !fs::is_regular_file(interpreter))
        {
            SetWindowTextW(statusLabel, L"Setup could not start its runtime. Choose Python in Advanced.");
            return;
        }
        SYSTEMTIME now;
        GetLocalTime(&now);
        wchar_t suffix[64];
        swprintf_s(suffix, L"Venom-%04u%02u%02u-%02u%02u%02u-%03u", now.wYear, now.wMonth,
                   now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
        const auto output = packageRoot.parent_path() / L"Venom Builds" / suffix;
        if (hasReparsePoint(output) || fs::exists(output))
            throw std::runtime_error("Choose a private output folder in Advanced.");
        values[PythonField] = interpreter.wstring();
        values[OutputField] = output.wstring();
        SetWindowTextW(fieldInputs[OutputField], output.c_str());
        activeOutput = output;
        running = true;
        checkRun = requestCheck;
        simpleStarted = true;
        setInputsEnabled(false);
        SetWindowPos(mainWindow, nullptr, 0, 0, 740, 575,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowTextW(statusLabel, checkRun ? L"Checking your files…" : L"Installing. Setup compiles your game files on this PC; this can take several minutes.");
        SetWindowTextW(checklistLabel, L"");
        logTail.clear();
        setupLog.clear();
        if (!checkRun)
        {
            std::error_code logError;
            const auto folder = output.parent_path() / L"logs";
            fs::create_directories(folder, logError);
            if (!logError) setupLog = folder / (std::wstring(L"setup-") + (suffix + 6) + L".log");
        }
        appendLog(checkRun ? L"\r\n[Checking your files.]\r\n"
                           : L"\r\n[Checking game files and preparing the installation.]\r\n");
        ownedBuildThread = std::thread(runPipeline, values, false, false, true);
    }
    catch (const std::exception &error)
    {
        running = false;
        setInputsEnabled(true);
        SetWindowTextW(statusLabel, decodeUtf8(error.what()).c_str());
    }
}
void layoutControls(int width, int height);
void startQuickInstall();
// After a drop or Browse, check the chosen files right away (no build) and show the checklist.
void startFileCheck()
{
#ifdef VENOM_STATIC_TEST
    return;  // the console regressions never start a backend process
#endif
    if (running || uiSelfTest) return;
    requestCheck = true;
    startQuickInstall();
    requestCheck = false;
}
void setSimpleMode(bool simple)
{
    simpleMode = simple;
    SetWindowTextW(advancedButton, simpleMode ? L"Advanced" : L"Simple setup");
    SetWindowTextW(buildButton, simpleMode ? L"Install" : L"Build and install");
    SetWindowTextW(fieldLabels[RetailField], simpleMode ? L"Game files" : fields[RetailField].label);
    SetWindowTextW(introductionLabel, simpleMode ? WhatYouNeed
                                                 : L"Choose the owned files and installation output.");
    SetWindowPos(mainWindow, nullptr, 0, 0, simpleMode ? 740 : 1120,
                 simpleMode ? (simpleStarted ? 575 : 375) : 900, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    RECT bounds{};
    GetClientRect(mainWindow, &bounds);
    layoutControls(bounds.right, bounds.bottom);
}
// Files and folders dropped onto the window or onto VenomInstaller.exe become the inputs.
void applyDroppedPaths(const std::vector<std::wstring> &paths)
{
    if (running || paths.empty()) return;
    std::error_code error;
    if (!simpleMode && paths.size() == 1 && fs::is_directory(paths[0], error))
    {
        SetWindowTextW(fieldInputs[RetailField], paths[0].c_str());
        return;
    }
    if (!simpleMode) setSimpleMode(true);
    SetWindowTextW(fieldInputs[RetailField], joinInputs(paths).c_str());
    startFileCheck();
}
HWND createControl(const wchar_t *className, const wchar_t *caption, DWORD style, int id = 0)
{
    auto controlHandle = CreateWindowExW(
        style & WS_BORDER ? WS_EX_CLIENTEDGE : 0, className, caption, WS_CHILD | WS_VISIBLE | style,
        0, 0, 1, 1, mainWindow, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(controlHandle, WM_SETFONT, (WPARAM)uiFont, TRUE);
    return controlHandle;
}
void layoutControls(int width, int height)
{
    const bool basic = simpleMode && !uiSelfTest;
    for (int i = 0; i < FieldCount; ++i)
    {
        const int visibility = !basic || i == RetailField ? SW_SHOW : SW_HIDE;
        ShowWindow(fieldInputs[i], visibility);
        ShowWindow(fieldLabels[i], visibility);
        if (browseButtons[i]) ShowWindow(browseButtons[i], visibility);
    }
    for (HWND control : {reviewButton, loadButton, rememberBox, resumeBox})
        ShowWindow(control, basic ? SW_HIDE : SW_SHOW);
    ShowWindow(advancedButton, uiSelfTest ? SW_HIDE : SW_SHOW);
    ShowWindow(progressLog, !basic || simpleStarted ? SW_SHOW : SW_HIDE);
    std::error_code error;
    ShowWindow(openButton, !basic || fs::is_directory(activeOutput, error) ? SW_SHOW : SW_HIDE);
    if (basic)
    {
        ShowWindow(checklistLabel, SW_SHOW);
        MoveWindow(introductionLabel, 24, 14, width - 48, 96, TRUE);
        MoveWindow(fieldLabels[RetailField], 24, 116, width - 48, 22, TRUE);
        MoveWindow(fieldInputs[RetailField], 24, 140, width - 160, 28, TRUE);
        MoveWindow(browseButtons[RetailField], width - 125, 140, 101, 28, TRUE);
        MoveWindow(checklistLabel, 24, 174, width - 48, 36, TRUE);
        MoveWindow(buildButton, 24, 214, 118, 32, TRUE);
        MoveWindow(advancedButton, 154, 214, 110, 32, TRUE);
        MoveWindow(openButton, width - 184, 214, 160, 32, TRUE);
        MoveWindow(statusLabel, 24, 258, width - 48, 42, TRUE);
        MoveWindow(progressLog, 24, 304, width - 48, std::max(70, height - 328), TRUE);
        return;
    }
    ShowWindow(checklistLabel, SW_HIDE);
    MoveWindow(introductionLabel, 16, 12, width - 32, 40, TRUE);
    int y = 60, labelWidth = 330, editWidth = std::max(200, width - 460);
    for (int fieldIndex = 0; fieldIndex < FieldCount; ++fieldIndex)
    {
        MoveWindow(fieldLabels[fieldIndex], 16, y + 4, labelWidth - 6, 24, TRUE);
        MoveWindow(fieldInputs[fieldIndex], 346, y, editWidth, 25, TRUE);
        if (browseButtons[fieldIndex])
        {
            MoveWindow(browseButtons[fieldIndex], 352 + editWidth, y, 88, 25, TRUE);
        }
        y += 30;
    }
    MoveWindow(rememberBox, 16, y, width - 32, 24, TRUE);
    y += 26;
    MoveWindow(resumeBox, 16, y, width - 32, 24, TRUE);
    y += 32;
    MoveWindow(loadButton, 16, y, 155, 30, TRUE);
    MoveWindow(reviewButton, 180, y, 150, 30, TRUE);
    MoveWindow(buildButton, 339, y, 175, 30, TRUE);
    MoveWindow(openButton, 523, y, 170, 30, TRUE);
    MoveWindow(advancedButton, 705, y, 135, 30, TRUE);
    y += 38;
    MoveWindow(statusLabel, 16, y, width - 32, 36, TRUE);
    y += 40;
    MoveWindow(progressLog, 16, y, width - 32, std::max(80, height - y - 16), TRUE);
}
LRESULT CALLBACK windowProcedure(HWND windowHandle, UINT message, WPARAM wordParameter,
                                 LPARAM longParameter)
{
    switch (message)
    {
    case WM_CREATE: {
        mainWindow = windowHandle;
        uiFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        introductionLabel =
            createControl(L"STATIC",
                          L"Build Fight Night Champion Venom from your owned retail game, exact "
                          L"TU2 and DLC.\r\nChoose private output with sufficient drive space. "
                          L"This installer never launches the game.",
                          0);
        for (int fieldIndex = 0; fieldIndex < FieldCount; ++fieldIndex)
        {
            fieldLabels[fieldIndex] = createControl(L"STATIC", fields[fieldIndex].label, 0);
            fieldInputs[fieldIndex] =
                createControl(L"EDIT", fields[fieldIndex].initial,
                              WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 100 + fieldIndex);
            SendMessageW(fieldInputs[fieldIndex], EM_SETLIMITTEXT, 32760, 0);
            if (fields[fieldIndex].hasBrowseButton)
            {
                browseButtons[fieldIndex] = createControl(
                    L"BUTTON", fieldIndex == OutputField ? L"Parent..." : L"Browse...",
                    WS_TABSTOP | BS_PUSHBUTTON, 200 + fieldIndex);
            }
        }
        rememberBox = createControl(
            L"BUTTON",
            L"Remember input paths only inside selected output after the pipeline creates it",
            WS_TABSTOP | BS_AUTOCHECKBOX, RememberInputsId);
        SendMessageW(rememberBox, BM_SETCHECK, BST_CHECKED, 0);
        resumeBox = createControl(L"BUTTON",
                                  L"Resume exact existing output (completed, hash-verified stages "
                                  L"only; incomplete stages preserved)",
                                  WS_TABSTOP | BS_AUTOCHECKBOX, ResumeBuildId);
        loadButton = createControl(L"BUTTON", L"Load previous inputs...", WS_TABSTOP, LoadInputsId);
        reviewButton =
            createControl(L"BUTTON", L"Review exact command", WS_TABSTOP, ReviewCommandId);
        buildButton = createControl(L"BUTTON", L"Build and install", WS_TABSTOP | BS_DEFPUSHBUTTON,
                                    BuildCommandId);
        openButton = createControl(L"BUTTON", L"Open output folder", WS_TABSTOP, OpenOutputId);
        advancedButton = createControl(L"BUTTON", L"Advanced", WS_TABSTOP, AdvancedId);
        checklistLabel = createControl(L"STATIC", L"", 0);
        if (!uiSelfTest)
        {
            SetWindowTextW(introductionLabel, WhatYouNeed);
            SetWindowTextW(fieldLabels[RetailField], L"Game files");
            SetWindowTextW(buildButton, L"Install");
            DragAcceptFiles(windowHandle, TRUE);
        }
        statusLabel = createControl(L"STATIC",
                                    L"Select inputs, then review command. Exact owned-media "
                                    L"validation is performed by the backend.",
                                    0);
        progressLog = createControl(L"EDIT", L"",
                                    WS_BORDER | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                                        ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL);
        SendMessageW(progressLog, EM_SETLIMITTEXT, 260000, 0);
        if (!uiSelfTest)
            SetWindowTextW(statusLabel, L"Install files go into Venom Builds beside the extracted installer.");
        RECT bounds{};
        GetClientRect(windowHandle, &bounds);
        layoutControls(bounds.right, bounds.bottom);
        return 0;
    }
    case WM_SIZE:
        layoutControls(LOWORD(longParameter), HIWORD(longParameter));
        return 0;
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wordParameter;
        std::vector<std::wstring> paths;
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT index = 0; index < count && index < 256; ++index)
        {
            const UINT length = DragQueryFileW(drop, index, nullptr, 0);
            std::wstring path(length + 1, L'\0');
            DragQueryFileW(drop, index, path.data(), length + 1);
            path.resize(length);
            if (!path.empty()) paths.push_back(path);
        }
        DragFinish(drop);
        if (!uiSelfTest) applyDroppedPaths(paths);
        return 0;
    }
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)longParameter)->ptMinTrackSize = simpleMode && !uiSelfTest ? POINT{650, 375} : POINT{960, 800};
        return 0;
    case WM_COMMAND: {
        if (uiSelfTest)
        {
            // The scenario drives only the shared handler, never dialogs or Explorer.
            return 0;
        }
        int controlId = LOWORD(wordParameter);
        if (controlId >= 200 && controlId < 200 + FieldCount)
        {
            int fieldIndex = controlId - 200;
            auto selectedPath = selectPath(
                fields[fieldIndex].folder,
                fieldIndex == OutputField ? L"Choose parent for a NEW private Venom build folder"
                                          : simpleMode && fieldIndex == RetailField
                                              ? L"Choose the folder with your Fight Night Champion files"
                                              : fields[fieldIndex].label);
            if (!selectedPath.empty())
            {
                if (fieldIndex == OutputField)
                {
                    SYSTEMTIME timestamp;
                    GetLocalTime(&timestamp);
                    wchar_t suffix[80];
                    wsprintfW(suffix, L"Venom-build-%04u%02u%02u-%02u%02u%02u", timestamp.wYear,
                              timestamp.wMonth, timestamp.wDay, timestamp.wHour, timestamp.wMinute,
                              timestamp.wSecond);
                    selectedPath = (fs::path(selectedPath) / suffix).wstring();
                }
                SetWindowTextW(fieldInputs[fieldIndex], selectedPath.c_str());
                if (simpleMode && fieldIndex == RetailField) startFileCheck();
            }
            return 0;
        }
        if (controlId == ReviewCommandId)
        {
            reviewAndStart(false);
        }
        else if (controlId == BuildCommandId)
        {
            if (simpleMode) startQuickInstall();
            else reviewAndStart(true);
        }
        else if (controlId == AdvancedId && !running)
        {
            setSimpleMode(!simpleMode);
        }
        else if (controlId == LoadInputsId)
        {
            loadInputs();
        }
        else if (controlId == OpenOutputId)
        {
            auto selectedPath =
                running ? activeOutput : fs::path(windowText(fieldInputs[OutputField]));
            if (!selectedPath.empty() && fs::is_directory(selectedPath))
            {
                ShellExecuteW(windowHandle, L"open", selectedPath.c_str(), nullptr, nullptr,
                              SW_SHOWNORMAL);
            }
            else
            {
                MessageBoxW(windowHandle, L"Selected output does not exist yet.", L"Private output",
                            MB_OK);
            }
        }
        return 0;
    }
    case LogMessage: {
        auto logText = (std::wstring *)longParameter;
        appendLog(*logText);
        logTail = (logTail + *logText).substr(logTail.size() + logText->size() > 8192 ? logTail.size() + logText->size() - 8192 : 0);
        for (auto at = logTail.find(L"CHECKLIST {"); at != std::wstring::npos; at = logTail.find(L"CHECKLIST {"))
        {
            const auto end = logTail.find(L'}', at);
            if (end == std::wstring::npos) break;
            SetWindowTextW(checklistLabel, checklistText(logTail.substr(at, end - at + 1)).c_str());
            logTail.erase(0, end + 1);
        }
        delete logText;
        return 0;
    }
    case BuildDoneMessage:
        if (ownedBuildThread.joinable())
        {
            ownedBuildThread.join();
        }
        running = false;
        setInputsEnabled(true);
        if (checkRun && wordParameter == 0) activeOutput.clear();
        if (simpleMode && !uiSelfTest)
        {
            const auto failed = [&](const std::wstring &text) {
                return text + (setupLog.empty() ? L" See the details below."
                                                : L" See the details below. Log: " + setupLog.wstring());
            };
            SetWindowTextW(statusLabel, (checkRun && wordParameter == 0
                ? std::wstring(L"Your files are complete and verified. Click Install.")
                : checkRun
                ? std::wstring(L"Some files are missing or different (see the checklist and details below).")
                : wordParameter == 0
                ? std::wstring(L"Installation complete. Click Open output folder and double-click Play Venom.")
                : failed(L"Setup did not finish.")).c_str());
            RECT bounds{};
            GetClientRect(windowHandle, &bounds);
            layoutControls(bounds.right, bounds.bottom);
            checkRun = false;
        }
        else
        {
            SetWindowTextW(statusLabel, wordParameter == 0
                ? L"Build and install complete."
                : L"Build or install failed. See the details below.");
        }
        if (uiSelfTest)
        {
            finishUiSelfTest(static_cast<DWORD>(wordParameter));
        }
        return 0;
    case SelfTestStartMessage:
        if (uiSelfTest)
        {
            beginUiSelfTest();
        }
        return 0;
    case WM_TIMER:
        if (uiSelfTest && wordParameter == SelfTestTimerId &&
            GetTickCount64() >= uiSelfTest->deadline)
        {
            uiSelfTest->timedOut = true;
            uiSelfTest->failure = "Finite self-test deadline reached";
            selfTestCancelRequested.store(true);
            KillTimer(windowHandle, SelfTestTimerId);
        }
        return 0;
    case WM_CLOSE:
        if (uiSelfTest)
        {
            uiSelfTest->failure = "Own self-test window closed before completion";
            if (running)
            {
                selfTestCancelRequested.store(true);
            }
            else
            {
                finishUiSelfTest(ERROR_CANCELLED);
            }
            return 0;
        }
        if (running)
        {
            MessageBoxW(windowHandle,
                        L"Build running. Keep this window open until it exits. Logs and incomplete "
                        L"stages are preserved in selected output.",
                        L"Build running", MB_OK);
            return 0;
        }
        DestroyWindow(windowHandle);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(uiSelfTest ? uiSelfTest->exitCode : 0);
        return 0;
    }
    return DefWindowProcW(windowHandle, message, wordParameter, longParameter);
}
#ifdef VENOM_STATIC_TEST
int wmain(int argumentCount, wchar_t **argumentValues)
{
    if (argumentCount == 2 && std::wstring(argumentValues[1]) == L"--job-test-child")
    {
        Sleep(INFINITE);
        return 9;
    }
    if (argumentCount == 3 && std::wstring(argumentValues[1]) == L"--describe-ui-self-test")
    {
        try
        {
            fs::path path(argumentValues[2]);
            selfTestRequire(privateQaPath(path.parent_path()),
                            "Descriptor requires private E QA data");
            auto scenario = parseSelfTestScenario(readScenario(path));
            packageRoot = scenario.sourceRoot;
            auto command =
                strictUtf8(makeCommandLine(makePipelineArguments(scenario.values, true)));
            auto description = std::string("{\"commandLine\":") + jsonString(command) +
                               ",\"commandSha256\":" + jsonString(sha256Text(command)) + "}\n";
            std::fwrite(description.data(), 1, description.size(), stdout);
            return 0;
        }
        catch (const std::exception &error)
        {
            std::fprintf(stderr, "%s\n", error.what());
            return 20;
        }
    }
    unsigned diagnosticCases = 0;
    try
    {
        diagnosticCases = selfTestScenarioRegressions();
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "Diagnostic schema regression: %s\n", error.what());
        return 21;
    }
    // Exercise actual Windows argument parsing, including shell metacharacters as data.
    std::vector<std::wstring> cases = {L"",
                                       L"plain",
                                       L"E:\\Private output\\",
                                       L"a\"b",
                                       L"\\\"",
                                       L"a & whoami | < > ^ %PATH% $(test)",
                                       L"\u0394\u4e2d\u6587",
                                       L"\\\\server\\folder with spaces\\"};
    for (unsigned caseIndex = 0; caseIndex < 240; ++caseIndex)
    {
        std::wstring argument;
        for (unsigned characterIndex = 0; characterIndex < caseIndex % 17; ++characterIndex)
        {
            argument += L"ab \\\"&"[(caseIndex * 37 + characterIndex * 13) % 6];
        }
        cases.push_back(argument);
    }
    for (const auto &argument : cases)
    {
        auto commandLine = L"self.exe " + quoteArgument(argument);
        int count = 0;
        auto parsedArguments = CommandLineToArgvW(commandLine.c_str(), &count);
        if (!parsedArguments || count != 2 || parsedArguments[1] != argument)
        {
            if (parsedArguments)
            {
                LocalFree(parsedArguments);
            }
            return 1;
        }
        LocalFree(parsedArguments);
    }
    if (!isSameOrInside(L"E:/private/build", L"e:/PRIVATE") ||
        isSameOrInside(L"E:/private-other", L"E:/private"))
    {
        return 2;
    }
    packageRoot = L"E:/source package";
    std::vector<std::wstring> inputValues(FieldCount, L"x");
    inputValues[AptOverrideField] = L"";
    inputValues[InstallField] = L"";
    inputValues[PreviousOutputField] = L"";
    auto parsedArguments = makePipelineArguments(inputValues, false);
    if (std::find(parsedArguments.begin(), parsedArguments.end(), L"--apt-tools-root") !=
            parsedArguments.end() ||
        std::find(parsedArguments.begin(), parsedArguments.end(), L"--resume") !=
            parsedArguments.end())
    {
        return 3;
    }
    if (std::find(parsedArguments.begin(), parsedArguments.end(), L"--previous-output") != parsedArguments.end())
        return 8;
    inputValues[PreviousOutputField] = L"E:/previous Venom output";
    auto upgradeArguments = makePipelineArguments(inputValues, false);
    auto previousOption = std::find(upgradeArguments.begin(), upgradeArguments.end(), L"--previous-output");
    if (previousOption == upgradeArguments.end() || std::next(previousOption) == upgradeArguments.end() ||
        *std::next(previousOption) != inputValues[PreviousOutputField])
        return 9;
    inputValues[PreviousOutputField].clear();
    auto resumedArguments = makePipelineArguments(inputValues, true);
    if (resumedArguments.back() != L"--resume")
    {
        return 4;
    }
    inputValues[InstallField] = L"E:/private/build/installed-new";
    auto installArguments = makePipelineArguments(inputValues, true);
    if (std::find(installArguments.begin(), installArguments.end(), L"--install-root") ==
        installArguments.end())
    {
        return 5;
    }
    // Verify kill-on-close containment against this console test's own suspended child.
    // No GUI, game, SDK compiler, source media, or unrelated process participates.
    HANDLE job = createOwnedBuildJob();
    wchar_t executablePath[32768];
    GetModuleFileNameW(nullptr, executablePath, 32768);
    auto childCommand = makeCommandLine({executablePath, L"--job-test-child"});
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(executablePath, childCommand.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &child))
    {
        CloseHandle(job);
        return 6;
    }
    if (!AssignProcessToJobObject(job, child.hProcess))
    {
        TerminateProcess(child.hProcess, ERROR_GEN_FAILURE);
        CloseHandle(job);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        return 7;
    }
    ResumeThread(child.hThread);
    CloseHandle(child.hThread);
    CloseHandle(job);
    DWORD waitStatus = WaitForSingleObject(child.hProcess, 5000);
    DWORD childExitCode = STILL_ACTIVE;
    GetExitCodeProcess(child.hProcess, &childExitCode);
    if (waitStatus != WAIT_OBJECT_0 || childExitCode == STILL_ACTIVE)
    {
        TerminateProcess(child.hProcess, ERROR_GEN_FAILURE);
        CloseHandle(child.hProcess);
        return 8;
    }
    CloseHandle(child.hProcess);
    // v0.1.12: several dropped inputs, launch arguments and the window's own WM_DROPFILES handler.
    const std::vector<std::wstring> dropped{L"E:\\Games\\Fight Night Champion (USA, Europe).iso",
                                            L"D:\\Owned \u0394\u4e2d\\TU_12K228L_000000C000000.00000000000G3",
                                            L"F:\\DLC folder with spaces"};
    if (splitInputs(L"  " + joinInputs(dropped) + L" | \"" + dropped[0] + L"\" |  ") != dropped)
        return 30;
    {
        std::vector<wchar_t *> argv{const_cast<wchar_t *>(L"VenomInstaller.exe")};
        for (const auto &item : dropped) argv.push_back(const_cast<wchar_t *>(item.c_str()));
        if (launchInputs((int)argv.size(), argv.data()) != dropped) return 31;
        wchar_t *maintenance[] = {const_cast<wchar_t *>(L"x.exe"), const_cast<wchar_t *>(L"--verify")};
        if (!launchInputs(2, maintenance).empty()) return 32;
    }
    inputValues[RetailField] = joinInputs(dropped);
    inputValues[PythonField] = L"E:/python/python.exe";
    auto quickArguments = makeQuickArguments(inputValues);
    if (std::count(quickArguments.begin(), quickArguments.end(), L"--game-folder") != 3 ||
        quickArguments.back() != inputValues[OutputField] ||
        (checkRun = true, makeQuickArguments(inputValues).back() != L"--check") || (checkRun = false) ||
        std::find(quickArguments.begin(), quickArguments.end(), dropped[1]) == quickArguments.end())
        return 33;
    {
        WNDCLASSEXW testClass{};
        testClass.cbSize = sizeof(testClass);
        testClass.lpfnWndProc = windowProcedure;
        testClass.hInstance = GetModuleHandleW(nullptr);
        testClass.lpszClassName = L"VenomDropRegression";
        RegisterClassExW(&testClass);
        HWND window = CreateWindowExW(0, testClass.lpszClassName, L"drop test", WS_OVERLAPPEDWINDOW, 0, 0,
                                      740, 325, nullptr, nullptr, testClass.hInstance, nullptr);
        if (!window) return 34;
        std::wstring list;
        for (const auto &item : dropped) list += item + L'\0';
        list += L'\0';
        HGLOBAL memory = GlobalAlloc(GHND, sizeof(DROPFILES) + list.size() * sizeof(wchar_t));
        auto header = (DROPFILES *)GlobalLock(memory);
        header->pFiles = sizeof(DROPFILES);
        header->fWide = TRUE;
        std::memcpy((char *)header + sizeof(DROPFILES), list.data(), list.size() * sizeof(wchar_t));
        GlobalUnlock(memory);
        simpleMode = false;  // a several-item drop in Advanced switches back to the simple field
        SendMessageW(window, WM_DROPFILES, (WPARAM)memory, 0);
        const bool accepted = (GetWindowLongW(window, GWL_EXSTYLE) & WS_EX_ACCEPTFILES) != 0;
        const auto field = windowText(fieldInputs[RetailField]);
        DestroyWindow(window);
        if (!accepted || !simpleMode || splitInputs(field) != dropped) return 35;
    }
    if (checklistText(L"CHECKLIST {\"game\": true, \"tu2\": false, \"dlc\": 11, \"dlcTotal\": 12, \"missing\": "
                      L"[\"All Champion Mode Boxers\"]}") !=
        L"Game: found     TU2: MISSING     DLC: 11 of 12 (missing or different: All Champion Mode Boxers)")
        return 36;
    std::printf("PASS drop and launch inputs: 3 paths (spaces, unicode), WM_DROPFILES, exe arguments, checklist\n");
    std::printf(
        "PASS 248 Windows argument round trips; %u diagnostic schema cases; owned-job cleanup\n",
        diagnosticCases);
    return 0;
}
#else
// v0.1.9: VenomInstaller.exe --verify | --repair | --update [install folder]
// Runs Quick-Python.ps1 (portable Python, then Quick-Install-Venom.py --verify/--repair/--update)
// in the calling console without opening the window. The default install folder is
// "Venom Builds" beside the extracted installer (the single active install there).
// Exit code: 0 all match / done, 3 differences remain, other values errors.
int runMaintenanceCommand(const std::wstring &mode, std::wstring install)
{
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    const bool redirected = out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN;
    if (!redirected && !AttachConsole(ATTACH_PARENT_PROCESS))
        AllocConsole();
    auto report = [&](const std::string &text) {
        HANDLE target = redirected ? out : CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr,
                                                       OPEN_EXISTING, 0, nullptr);
        DWORD written = 0;
        WriteFile(target, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
        if (!redirected && target != INVALID_HANDLE_VALUE) CloseHandle(target);
    };
    try
    {
        if (install.empty()) install = (packageRoot.parent_path() / L"Venom Builds").wstring();
        fs::path target = fs::absolute(fs::path(install));
        fs::path output = target;  // Quick-Python keeps its cache beside the output folder
        if (fs::is_regular_file(target / L"venom-install.json")) output = target.parent_path();
        else if (!fs::is_regular_file(target / L"installed" / L"venom-install.json"))
            output = target / L".venom-maintenance-run";
        const auto shell = systemPowerShell();
        std::ifstream script(packageRoot / L"native/installer/Quick-Python.ps1", std::ios::binary);
        if (shell.empty() || !script) throw std::runtime_error("Setup files are missing.");
        const std::string body{std::istreambuf_iterator<char>(script), {}};
        std::vector<std::wstring> arguments{
            shell.wstring(), L"-NoProfile", L"-NonInteractive", L"-ExecutionPolicy", L"Bypass", L"-Command",
            L"& {\r\n" + decodeUtf8(body) + L"\r\n} -InstallerDirectory " +
                powerShellLiteral((packageRoot / L"native/installer").wstring()) + L" -Output " +
                powerShellLiteral(output.wstring()) + L" -Mode " + mode + L" -Install " +
                powerShellLiteral(target.wstring())};
        auto commandLine = makeCommandLine(arguments);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        if (redirected)
        {
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
            startup.hStdOutput = out;
            startup.hStdError = err && err != INVALID_HANDLE_VALUE ? err : out;
        }
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(shell.c_str(), commandLine.data(), nullptr, nullptr, redirected, 0, nullptr,
                            packageRoot.c_str(), &startup, &process))
            throw std::runtime_error("Cannot start Windows PowerShell.");
        CloseHandle(process.hThread);
        WaitForSingleObject(process.hProcess, INFINITE);
        DWORD code = 1;
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hProcess);
        return static_cast<int>(code);
    }
    catch (const std::exception &error)
    {
        report(std::string("VenomInstaller: ") + error.what() + "\n");
        return 2;
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t executablePath[32768];
    GetModuleFileNameW(nullptr, executablePath, 32768);
    packageRoot = fs::path(executablePath).parent_path();
    int argumentCount = 0;
    auto arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    std::vector<std::wstring> droppedInputs;
    try
    {
        selfTestRequire(arguments != nullptr, "Cannot parse installer arguments");
        // v0.1.12: files or folders dropped onto VenomInstaller.exe arrive as plain path arguments.
        // Earlier builds treated them as a malformed self-test request and exited silently.
        droppedInputs = launchInputs(argumentCount, arguments);
        if (!droppedInputs.empty()) argumentCount = 1;
        if (argumentCount >= 2 && argumentCount <= 3)
        {
            const std::wstring option = arguments[1];
            if (option == L"--verify" || option == L"--repair" || option == L"--update")
            {
                const std::wstring install = argumentCount == 3 ? arguments[2] : L"";
                LocalFree(arguments);
                const int code = runMaintenanceCommand(option.substr(2), install);
                CoUninitialize();
                return code;
            }
        }
        if (argumentCount != 1)
        {
            selfTestRequire(argumentCount == 5 && std::wstring(arguments[1]) == L"--ui-self-test" &&
                                std::wstring(arguments[3]) == L"--scenario-sha256",
                            "Use --ui-self-test <scenario.ini> --scenario-sha256 <SHA256>");
            configureUiSelfTest(arguments[2], strictUtf8(arguments[4]), executablePath);
        }
        LocalFree(arguments);
    }
    catch (const std::exception &error)
    {
        if (arguments)
            LocalFree(arguments);
        DWORD written = 0;
        auto text = std::string(error.what()) + "\n";
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text.data(), static_cast<DWORD>(text.size()),
                  &written, nullptr);
        CoUninitialize();
        return 2;
    }
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
    windowClass.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    windowClass.lpszClassName = L"VenomOwnedBuildInstaller";
    RegisterClassExW(&windowClass);
    HWND windowHandle = CreateWindowExW(
        uiSelfTest ? WS_EX_NOACTIVATE : 0, windowClass.lpszClassName,
        L"Fight Night Champion Venom - Setup", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
        CW_USEDEFAULT, uiSelfTest ? 1120 : 740, uiSelfTest ? 900 : 375,
        nullptr, nullptr, instance, nullptr);
    if (!windowHandle)
    {
        return 1;
    }
    ShowWindow(windowHandle, uiSelfTest ? SW_SHOWNOACTIVATE : show);
    if (!uiSelfTest && !droppedInputs.empty()) applyDroppedPaths(droppedInputs);
    if (uiSelfTest)
    {
        if (!PostMessageW(windowHandle, SelfTestStartMessage, 0, 0))
        {
            uiSelfTest->failure = "Cannot queue own self-test start";
            finishUiSelfTest(ERROR_GEN_FAILURE);
        }
    }
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (!IsDialogMessageW(windowHandle, &message))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    CoUninitialize();
    return (int)message.wParam;
}
#endif
