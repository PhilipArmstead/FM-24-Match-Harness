// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../ui/constants.h"
#include "files.h"
#include "paths.h"
#include "protocol.h"
#include "test.h"
#include "tests.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <time.h>
#include <windows.h>


static int errorMessages;
static wchar_t lastError[1024]; // the last error message box's text
static unsigned discardPrompts;
static int discardAnswer = IDNO;
static bool calibriInstalled;
static time_t testTime(time_t *out);
static int testMessageBox(HWND window, const wchar_t *text, const wchar_t *caption, UINT type);
static int WINAPI
testEnumFontFamiliesExW(HDC dc, LOGFONTW *font, FONTENUMPROCW callback, LPARAM data, DWORD flags);
static HRESULT WINAPI testCoCreateInstance(
	REFCLSID classId,
	IUnknown *outer,
	DWORD context,
	REFIID interfaceId,
	void **out
);
static HRESULT WINAPI testShellItem(PCWSTR path, IBindCtx *context, REFIID interfaceId, void **out);
static INT_PTR WINAPI testDialogBox(
	HINSTANCE instance,
	LPCDLGTEMPLATEW dialogTemplate,
	HWND owner,
	DLGPROC procedure,
	LPARAM parameter
);

#define time testTime
#define MessageBoxW testMessageBox
#define CoCreateInstance testCoCreateInstance
#define EnumFontFamiliesExW testEnumFontFamiliesExW
#define SHCreateItemFromParsingName testShellItem
#define DialogBoxIndirectParamW testDialogBox
#include "../src/ui/fixture_window.c" // NOLINT(bugprone-suspicious-include): test internal UI callbacks.


#undef time
#undef MessageBoxW
#undef CoCreateInstance
#undef EnumFontFamiliesExW
#undef SHCreateItemFromParsingName
#undef DialogBoxIndirectParamW

static int WINAPI
testEnumFontFamiliesExW(HDC dc, LOGFONTW *font, FONTENUMPROCW callback, LPARAM data, DWORD flags) {
	ASSERT_BOOL_EQ(dc != NULL && flags == 0, true);
	ASSERT_INT_EQ(font->lfCharSet, DEFAULT_CHARSET);
	ASSERT_INT_EQ(wcscmp(font->lfFaceName, L"Calibri"), 0);
	if (!calibriInstalled) {
		return 1;
	}
	TEXTMETRICW metrics = {0};
	int result = callback(font, &metrics, TRUETYPE_FONTTYPE, data);
	ASSERT_INT_EQ(result, 0);
	return result;
}

static time_t testTime(time_t *out) {
	if (out) {
		*out = 12345;
	}
	return 12345;
}

static int testMessageBox(HWND window, const wchar_t *text, const wchar_t *caption, UINT type) {
	(void)window;
	(void)caption;
	if ((type & MB_ICONMASK) == MB_ICONWARNING) {
		ASSERT_BOOL_EQ((type & MB_YESNO) == MB_YESNO && (type & MB_DEFBUTTON2) != 0, true);
		++discardPrompts;
		return discardAnswer;
	}
	++errorMessages;
	(void)swprintf(lastError, sizeof lastError / sizeof lastError[0], L"%ls", text);
	return IDOK;
}

static const wchar_t *expectedSeeds;
static const wchar_t *expectedThreads;
static wchar_t expectedInput[HARNESS_PATH_LENGTH];
static bool expectedDetailed;
static bool expectedKeepBuild = true; // the "Skip rebuild" box starts checked
static bool expectedVenueInput;
static bool expectedPlayerInput;
static wchar_t simulationTemporary[HARNESS_PATH_LENGTH];
static unsigned simulationCalls;
static int simulationResult;
static HANDLE simulationRelease;
static HWND expectedProgressWindow;
static unsigned long threadLimit = 7;
static HANDLE replacementRelease;
static unsigned replacementCalls;
static int replacementResult;
static bool replacementLoadFailure;
static unsigned expectedSide = 1;
static const FixtureData *replacementInput;
static const wchar_t *expectedTeam;
static wchar_t replacementOutput[HARNESS_PATH_LENGTH];
static unsigned teamLists;
static bool teamListFailure;
static unsigned playerLists;
static bool playerListFailure;
static unsigned taskbarCreates;
static unsigned taskbarInitializations;
static unsigned taskbarReleases;
static unsigned taskbarStateCalls;
static unsigned taskbarValueCalls;
static TBPFLAG taskbarState;
static ULONGLONG taskbarCompleted;
static ULONGLONG taskbarTotal;
static HRESULT taskbarCreateResult = S_OK;
static HRESULT taskbarInitResult = S_OK;
static HRESULT taskbarStateResult = S_OK;
static HRESULT taskbarValueResult = S_OK;
static bool dialogSave;
static bool dialogBinary;
static unsigned dialogCreates;
static unsigned dialogReleases;
static unsigned shellReleases;
static HRESULT dialogCreateResult = S_OK;
static HRESULT dialogShowResult = HRESULT_FROM_WIN32(ERROR_CANCELLED);
static const wchar_t *dialogPath;
static const wchar_t *dialogFilename;
static HWND dialogOwner;
static IShellItem folderItem;
static IShellItem selectedItem;
static const wchar_t *fileLoadPath;
static const wchar_t *fileSaveInput;
static const wchar_t *fileSaveOutput;
static bool fileFailure;
static HANDLE fileRelease;
static unsigned fileLoads;
static unsigned fileSaves;
static bool binaryReplacement;

static ULONG STDMETHODCALLTYPE testDialogRelease(IFileDialog *dialog) {
	ASSERT_BOOL_EQ(dialog != NULL, true);
	++dialogReleases;
	return 0;
}

static HRESULT STDMETHODCALLTYPE
testDialogOptions(IFileDialog *dialog, FILEOPENDIALOGOPTIONS options) {
	(void)dialog;
	ASSERT_BOOL_EQ(
		options == (FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR |
								 (dialogSave ? FOS_OVERWRITEPROMPT | FOS_STRICTFILETYPES : FOS_FILEMUSTEXIST)),
		true
	);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE
testDialogTypes(IFileDialog *dialog, UINT count, const COMDLG_FILTERSPEC *types) {
	(void)dialog;
	ASSERT_INT_EQ((int)count, dialogSave ? 2 : 3);
	if (!dialogSave) {
		ASSERT_INT_EQ(wcscmp(types[0].pszSpec, L"*.bin;*.json"), 0);
		++types;
	}
	ASSERT_INT_EQ(wcscmp(types[0].pszSpec, L"*.json"), 0);
	ASSERT_INT_EQ(wcscmp(types[1].pszSpec, L"*.bin"), 0);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE testDialogTypeIndex(IFileDialog *dialog, UINT index) {
	(void)dialog;
	ASSERT_INT_EQ((int)index, dialogSave && dialogBinary ? 2 : 1);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE testDialogTitle(IFileDialog *dialog, LPCWSTR title) {
	(void)dialog;
	ASSERT_INT_EQ(wcscmp(title, dialogSave ? L"Save fixture as" : L"Open fixture"), 0);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE testDialogExtension(IFileDialog *dialog, LPCWSTR extension) {
	(void)dialog;
	ASSERT_INT_EQ(wcscmp(extension, dialogBinary ? L"bin" : L"json"), 0);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE testDialogFilename(IFileDialog *dialog, LPCWSTR filename) {
	(void)dialog;
	ASSERT_BOOL_EQ(dialogFilename != NULL, true);
	if (dialogFilename) {
		ASSERT_INT_EQ(wcscmp(filename, dialogFilename), 0);
	}
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE testDialogFolder(IFileDialog *dialog, IShellItem *folder) {
	(void)dialog;
	ASSERT_BOOL_EQ(folder == &folderItem, true);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE testDialogShow(IFileDialog *dialog, HWND owner) {
	(void)dialog;
	ASSERT_BOOL_EQ(owner == dialogOwner, true);
	return dialogShowResult;
}

static HRESULT STDMETHODCALLTYPE testDialogResult(IFileDialog *dialog, IShellItem **out) {
	(void)dialog;
	*out = &selectedItem;
	return S_OK;
}

static ULONG STDMETHODCALLTYPE testShellRelease(IShellItem *item) {
	ASSERT_BOOL_EQ(item == &folderItem || item == &selectedItem, true);
	++shellReleases;
	return 0;
}

static HRESULT STDMETHODCALLTYPE testShellPath(IShellItem *item, SIGDN kind, LPWSTR *out) {
	ASSERT_BOOL_EQ(item == &selectedItem && kind == SIGDN_FILESYSPATH, true);
	size_t size = (wcslen(dialogPath) + 1) * sizeof(wchar_t);
	*out = CoTaskMemAlloc(size);
	if (!*out) {
		return E_OUTOFMEMORY;
	}
	memcpy(*out, dialogPath, size);
	return S_OK;
}

static HRESULT WINAPI
testShellItem(PCWSTR path, IBindCtx *context, REFIID interfaceId, void **out) {
	wchar_t directory[HARNESS_PATH_LENGTH];
	ASSERT_BOOL_EQ(GetCurrentDirectoryW(HARNESS_PATH_LENGTH, directory) > 0, true);
	ASSERT_INT_EQ(wcscmp(path, directory), 0);
	ASSERT_BOOL_EQ(context == NULL && IsEqualGUID(interfaceId, &IID_IShellItem), true);
	*out = &folderItem;
	return S_OK;
}

static IFileDialog *testFileDialog(void) {
	static IFileDialogVtbl methods = {
		.Release = testDialogRelease,
		.SetOptions = testDialogOptions,
		.SetFileTypes = testDialogTypes,
		.SetFileTypeIndex = testDialogTypeIndex,
		.SetTitle = testDialogTitle,
		.SetDefaultExtension = testDialogExtension,
		.SetFileName = testDialogFilename,
		.SetFolder = testDialogFolder,
		.Show = testDialogShow,
		.GetResult = testDialogResult,
	};
	static IFileDialog dialog = {.lpVtbl = &methods};
	static IShellItemVtbl shellMethods = {
		.Release = testShellRelease,
		.GetDisplayName = testShellPath,
	};
	folderItem.lpVtbl = &shellMethods;
	selectedItem.lpVtbl = &shellMethods;
	return &dialog;
}

static HRESULT STDMETHODCALLTYPE testTaskbarInit(ITaskbarList3 *taskbar) {
	ASSERT_BOOL_EQ(taskbar != NULL, true);
	++taskbarInitializations;
	return taskbarInitResult;
}

static ULONG STDMETHODCALLTYPE testTaskbarRelease(ITaskbarList3 *taskbar) {
	ASSERT_BOOL_EQ(taskbar != NULL, true);
	++taskbarReleases;
	return 0;
}

static HRESULT STDMETHODCALLTYPE
testTaskbarState(ITaskbarList3 *taskbar, HWND window, TBPFLAG progress) {
	ASSERT_BOOL_EQ(taskbar != NULL && window == expectedProgressWindow, true);
	++taskbarStateCalls;
	taskbarState = progress;
	return taskbarStateResult;
}

static HRESULT STDMETHODCALLTYPE
testTaskbarValue(ITaskbarList3 *taskbar, HWND window, ULONGLONG completed, ULONGLONG total) {
	ASSERT_BOOL_EQ(taskbar != NULL && window == expectedProgressWindow, true);
	ASSERT_BOOL_EQ(taskbarState == TBPF_NORMAL && completed <= total && total > 0, true);
	++taskbarValueCalls;
	taskbarCompleted = completed;
	taskbarTotal = total;
	return taskbarValueResult;
}

static HRESULT WINAPI testCoCreateInstance(
	REFCLSID classId,
	IUnknown *outer,
	DWORD context,
	REFIID interfaceId,
	void **out
) {
	if (IsEqualGUID(classId, &CLSID_FileOpenDialog) || IsEqualGUID(classId, &CLSID_FileSaveDialog)) {
		ASSERT_BOOL_EQ(
			IsEqualGUID(classId, dialogSave ? &CLSID_FileSaveDialog : &CLSID_FileOpenDialog), true
		);
		ASSERT_BOOL_EQ(IsEqualGUID(interfaceId, &IID_IFileDialog), true);
		ASSERT_BOOL_EQ(outer == NULL && context == CLSCTX_INPROC_SERVER, true);
		++dialogCreates;
		*out = SUCCEEDED(dialogCreateResult) ? testFileDialog() : NULL;
		return dialogCreateResult;
	}
	static ITaskbarList3Vtbl methods = {.Release = testTaskbarRelease,
		.HrInit = testTaskbarInit,
		.SetProgressState = testTaskbarState,
		.SetProgressValue = testTaskbarValue};
	static ITaskbarList3 taskbar = {.lpVtbl = &methods};
	ASSERT_BOOL_EQ(IsEqualGUID(classId, &CLSID_TaskbarList), true);
	ASSERT_BOOL_EQ(IsEqualGUID(interfaceId, &IID_ITaskbarList3), true);
	ASSERT_BOOL_EQ(outer == NULL && context == CLSCTX_INPROC_SERVER, true);
	++taskbarCreates;
	*out = SUCCEEDED(taskbarCreateResult) ? &taskbar : NULL;
	return taskbarCreateResult;
}

unsigned long commands_defaultThreads(void) {
	return threadLimit;
}

int commands_runWithProgress(int argc, wchar_t **argv, uintptr_t progressWindow) {
	bool editedInput = expectedVenueInput || expectedPlayerInput;
	ASSERT_BOOL_EQ(progressWindow == (uintptr_t)expectedProgressWindow, true);
	ASSERT_BOOL_EQ(
		argc == 6 + (int)expectedDetailed + (int)expectedKeepBuild + (int)editedInput, true
	);
	ASSERT_INT_EQ(wcscmp(argv[1], L"run"), 0);
	if (editedInput) {
		ASSERT_BOOL_EQ(wcscmp(argv[2], expectedInput) != 0, true);
		wcscpy(simulationTemporary, argv[2]);
		wchar_t output[HARNESS_PATH_LENGTH];
		wcscpy(output, expectedInput);
		wcscpy(wcsrchr(output, L'.'), L".csv");
		ASSERT_INT_EQ(wcscmp(argv[4], output), 0);
		ByteBuffer json = {0};
		ASSERT_BOOL_EQ(files_read(argv[2], &json), true);
		if (expectedVenueInput) {
			char width[32], half[32];
			(void)snprintf(width, sizeof width, "\"u32\":%u", fixtureData_fromFloat(72.5f));
			(void)snprintf(half, sizeof half, "\"u32\":%u", fixtureData_fromFloat(36.25f));
			ASSERT_BOOL_EQ(strstr(buffer_string(&json), width) != NULL, true);
			ASSERT_BOOL_EQ(strstr(buffer_string(&json), half) != NULL, true);
		}
		if (expectedPlayerInput) {
			FixtureData *data = malloc(sizeof *data);
			ASSERT_BOOL_EQ(data != NULL, true);
			if (data) {
				char error[256];
				ASSERT_BOOL_EQ(
					fixtureData_read(buffer_string(&json), json.length, data, error, sizeof error), true
				);
				ASSERT_BOOL_EQ(data->teams[0].players[0].morale.value == 20, true);
				ASSERT_BOOL_EQ(data->teams[0].players[1].morale.value == 12, true);
				const FixturePlayer *player = &data->teams[1].players[11];
				ASSERT_BOOL_EQ(
					player->condition.value == 10000 && player->sharpness[0].value == 10000 &&
						player->sharpness[1].value == 10000 && player->fatigue.value == 0,
					true
				);
				free(data);
			}
		}
		buffer_free(&json);
	} else {
		ASSERT_INT_EQ(wcscmp(argv[2], expectedInput), 0);
	}
	ASSERT_INT_EQ(wcscmp(argv[3], expectedSeeds), 0);
	unsigned option = editedInput ? 5 : 4;
	ASSERT_INT_EQ(wcscmp(argv[option], L"--threads"), 0);
	ASSERT_INT_EQ(wcscmp(argv[option + 1], expectedThreads), 0);
	if (expectedDetailed) {
		ASSERT_INT_EQ(wcscmp(argv[option + 2], L"--detailed"), 0);
	}
	if (expectedKeepBuild) {
		ASSERT_INT_EQ(wcscmp(argv[option + 2 + (int)expectedDetailed], L"--keep-build"), 0);
	}
	ASSERT_BOOL_EQ(argv[argc] == NULL, true);
	++simulationCalls;
	ASSERT_BOOL_EQ(WaitForSingleObject(simulationRelease, 5000) == WAIT_OBJECT_0, true);
	return simulationResult;
}

int commands_replaceTeamWithResult(int argc, wchar_t **argv, char *result, size_t resultSize) {
	ASSERT_BOOL_EQ(argc == 5 && argv[argc] == NULL, true);
	ASSERT_INT_EQ(wcscmp(argv[1], expectedSide ? L"replace-away" : L"replace-home"), 0);
	ASSERT_INT_EQ(wcscmp(argv[2], binaryReplacement ? argv[4] : expectedInput), 0);
	ASSERT_INT_EQ(wcscmp(argv[3], expectedTeam), 0);
	ASSERT_BOOL_EQ(files_hasExtension(argv[4], L".json"), true);
	wcscpy(replacementOutput, argv[4]);
	++replacementCalls;
	ASSERT_BOOL_EQ(WaitForSingleObject(replacementRelease, 5000) == WAIT_OBJECT_0, true);
	(void)snprintf(
		result,
		resultSize,
		"%s",
		replacementResult
			? (expectedSide ? "error: that is the home team" : "error: that is the away team")
			: "ok"
	);
	if (!replacementResult) {
		ASSERT_BOOL_EQ(files_write(argv[4], "{\"replacement\":true}", 20), true);
	}
	return replacementResult;
}

int commands_listTeamsWithResult(int argc, wchar_t **argv, char *result, size_t resultSize) {
	ASSERT_BOOL_EQ(argc == 3 && argv[argc] == NULL, true);
	ASSERT_INT_EQ(wcscmp(argv[1], L"list-teams"), 0);
	++teamLists;
	if (teamListFailure) {
		(void)snprintf(result, resultSize, "error: FM24 is not running");
		return 1;
	}
	static const char list[] =
		"677\tLuton Town\n12\tAston Villa\r\n99\tUnited\n691\tNorwich City\n98\tUnited\nbad\n";
	ASSERT_BOOL_EQ(files_write(argv[2], list, sizeof list - 1), true);
	(void)snprintf(result, resultSize, "ok: 5 teams");
	return 0;
}

int commands_listPlayersWithResult(int argc, wchar_t **argv, char *result, size_t resultSize) {
	ASSERT_BOOL_EQ(argc == 3 && argv[argc] == NULL, true);
	ASSERT_INT_EQ(wcscmp(argv[1], L"list-players"), 0);
	++playerLists;
	if (playerListFailure) {
		(void)snprintf(result, resultSize, "error: FM24 is not running");
		return 1;
	}
	// Five players: one with a common name, one without a club; then a line with too few fields,
	// a player without names and a malformed line, which are skipped.
	static const char list[] = "40347\tMartin\t\xC3\x98"
														 "degaard\t\tArsenal\n"
														 "1001\tEdson\tArantes do Nascimento\tPel\xC3\xA9\t\n"
														 "2002\tThomas\tM\xC3\xBC"
														 "ller\t\tFC Bayern\n"
														 "3003\t\xC5\x81ukasz\tFabia\xC5\x84"
														 "ski\t\tWest Ham\n"
														 "5005\tJan\tBodegaard\t\t\r\n"
														 "6006\tToo\tFew\n"
														 "7007\t\t\t\t\n"
														 "bad\n";
	ASSERT_BOOL_EQ(files_write(argv[2], list, sizeof list - 1), true);
	(void)snprintf(result, resultSize, "ok: 7 players");
	return 0;
}

static unsigned developmentExports;
static wchar_t developmentPerson[16];       // the last export's unique ID
static const wchar_t *developmentExport; // the file an export copies, or NULL to fail

int commands_getDevelopmentWithResult(int argc, wchar_t **argv, char *result, size_t resultSize) {
	ASSERT_BOOL_EQ(argc == 4 && argv[argc] == NULL, true);
	ASSERT_INT_EQ(wcscmp(argv[1], L"get-development"), 0);
	ASSERT_BOOL_EQ(files_hasExtension(argv[3], L".json"), true);
	(void)swprintf(developmentPerson, 16, L"%ls", argv[2]);
	++developmentExports;
	if (!developmentExport) {
		(void)snprintf(result, resultSize, "error: no person with unique ID %ls", argv[2]);
		return 1;
	}
	ASSERT_BOOL_EQ(CopyFileW(developmentExport, argv[3], FALSE), true);
	(void)snprintf(result, resultSize, "ok");
	return 0;
}

static unsigned developCalls;
static int developResult;
static wchar_t developArguments[7][HARNESS_PATH_LENGTH]; // the last call's, from "develop"
static bool developInputHasPlayer; // the temporary file holds the form's person_uid

int commands_developWithResult(int argc, wchar_t **argv, char *result, size_t resultSize) {
	ASSERT_BOOL_EQ((argc == 6 || argc == 7) && argv[argc] == NULL, true);
	ASSERT_INT_EQ(wcscmp(argv[1], L"develop"), 0);
	for (int i = 1; i < 7; ++i) {
		(void)swprintf(developArguments[i - 1], HARNESS_PATH_LENGTH, L"%ls", i < argc ? argv[i] : L"");
	}
	ByteBuffer json = {0};
	developInputHasPlayer =
		files_read(argv[2], &json) &&
		strstr(buffer_string(&json), "{\"name\": \"person_uid\", \"u32\": 2000147523}") != NULL;
	buffer_free(&json);
	++developCalls;
	(void)snprintf(result, resultSize, developResult ? "error: FM24 is not running" : "ok");
	return developResult;
}

static unsigned swapPrompts;
static const wchar_t *swapEntry = L"";
static WPARAM swapButton = IDCANCEL;
static bool swapDuplicates;                  // tick "Allow duplicates?"
static bool expectedAllowDuplicate;                 // the swap passes --allow-duplicate
static wchar_t swapLabel[FIXTURE_TEXT + 16]; // the prompt's "Swap <name> for..."
static unsigned swapCalls;
static int swapResult;
static HANDLE swapRelease;
static const wchar_t *expectedBlock;
static const wchar_t *expectedPerson; // the unique ID injected

// Builds the real prompt from its template (modeless, so the test can drive it), keeps its label
// in `swapLabel`, enters `swapEntry` and presses `swapButton`. An invalid entry keeps the prompt
// open; the user then cancels it.
static INT_PTR WINAPI testDialogBox(
	HINSTANCE instance,
	LPCDLGTEMPLATEW dialogTemplate,
	HWND owner,
	DLGPROC procedure,
	LPARAM parameter
) {
	++swapPrompts;
	HWND dialog = CreateDialogIndirectParamW(instance, dialogTemplate, owner, procedure, parameter);
	ASSERT_BOOL_EQ(dialog != NULL, true);
	if (!dialog) {
		return -1;
	}
	wchar_t text[32];
	ASSERT_BOOL_EQ(GetWindowTextW(dialog, text, 32) > 0 && wcscmp(text, L"Swap player") == 0, true);
	ASSERT_BOOL_EQ(
		GetDlgItemTextW(dialog, IDOK, text, 32) > 0 && wcscmp(text, L"Confirm") == 0, true
	);
	ASSERT_BOOL_EQ(
		GetDlgItemTextW(dialog, IDCANCEL, text, 32) > 0 && wcscmp(text, L"Cancel") == 0, true
	);
	ASSERT_BOOL_EQ(
		GetDlgItemTextW(dialog, SWAP_PROMPT_NEW_LABEL, swapLabel, FIXTURE_TEXT + 16) > 0, true
	);
	// The new player's field is a drop-down that takes a typed name or ID.
	HWND newPlayer = GetDlgItem(dialog, SWAP_PROMPT_NEW_PLAYER);
	ASSERT_BOOL_EQ((GetWindowLongW(newPlayer, GWL_STYLE) & CBS_DROPDOWNLIST) == CBS_DROPDOWN, true);
	ASSERT_BOOL_EQ(
		SendMessageW(FindWindowExW(newPlayer, NULL, L"Edit", NULL), EM_GETLIMITTEXT, 0, 0) ==
			PLAYER_LABEL_LENGTH - 1,
		true
	);
	ASSERT_BOOL_EQ(SetDlgItemTextW(dialog, SWAP_PROMPT_NEW_PLAYER, swapEntry), true);
	// "Allow duplicates?" starts unticked.
	ASSERT_BOOL_EQ(
		GetDlgItemTextW(dialog, SWAP_PROMPT_DUPLICATES, text, 32) > 0 &&
			wcscmp(text, L"Allow duplicates?") == 0,
		true
	);
	ASSERT_BOOL_EQ(IsDlgButtonChecked(dialog, SWAP_PROMPT_DUPLICATES) == BST_UNCHECKED, true);
	ASSERT_BOOL_EQ(
		CheckDlgButton(dialog, SWAP_PROMPT_DUPLICATES, swapDuplicates ? BST_CHECKED : BST_UNCHECKED),
		true
	);
	SendMessageW(dialog, WM_COMMAND, swapButton, 0);
	// NOLINTNEXTLINE(performance-no-int-to-ptr): the parameter carries the prompt's pointer.
	const WindowState *state = ((const SwapPrompt *)parameter)->state;
	wchar_t id[SWAP_ID_LENGTH];
	bool listed = listedId(state->players, state->playerCount, swapEntry, id, SWAP_ID_LENGTH);
	INT_PTR answer = swapButton == IDOK && (listed || validSwapId(swapEntry)) ? IDOK : IDCANCEL;
	ASSERT_BOOL_EQ(state->swapPrompt == dialog, true);
	ASSERT_BOOL_EQ(DestroyWindow(dialog), true);
	ASSERT_BOOL_EQ(state->swapPrompt == NULL, true);
	return answer;
}

// Like inject-player: `swapResult` 1 is an unknown ID, 2 a player already in the fixture.
int commands_injectPlayerWithResult(int argc, wchar_t **argv, char *result, size_t resultSize) {
	ASSERT_BOOL_EQ(argc == (expectedAllowDuplicate ? 7 : 6) && argv[argc] == NULL, true);
	ASSERT_BOOL_EQ(!expectedAllowDuplicate || wcscmp(argv[6], L"--allow-duplicate") == 0, true);
	ASSERT_INT_EQ(wcscmp(argv[1], L"inject-player"), 0);
	ASSERT_INT_EQ(wcscmp(argv[2], expectedInput), 0);
	ASSERT_INT_EQ(wcscmp(argv[3], expectedBlock), 0);
	ASSERT_INT_EQ(wcscmp(argv[4], expectedPerson), 0);
	ASSERT_BOOL_EQ(files_hasExtension(argv[5], L".json"), true);
	wcscpy(replacementOutput, argv[5]);
	++swapCalls;
	ASSERT_BOOL_EQ(WaitForSingleObject(swapRelease, 5000) == WAIT_OBJECT_0, true);
	static const char *const results[] = {
		"ok",
		"error: no person with unique ID 404",
		"error: home.player[3] (Torre) is already this player; use --allow-duplicate to inject anyway",
	};
	(void)snprintf(result, resultSize, "%s", results[swapResult]);
	if (!swapResult) {
		ASSERT_BOOL_EQ(files_write(argv[5], "{\"swapped\":true}", 16), true);
	}
	return swapResult;
}

bool fixtureLoad_open(const wchar_t *path, FixtureData *out, char *error, size_t errorSize) {
	if (fileLoadPath) {
		ASSERT_INT_EQ(wcscmp(path, fileLoadPath), 0);
		++fileLoads;
		ASSERT_BOOL_EQ(WaitForSingleObject(fileRelease, 5000) == WAIT_OBJECT_0, true);
		if (fileFailure) {
			(void)snprintf(error, errorSize, "Cannot read the selected fixture.");
			return false;
		}
		memset(out, 0, sizeof *out);
		strcpy(out->teams[0].name, "Opened home");
		strcpy(out->teams[1].name, "Opened away");
		return true;
	}
	ASSERT_INT_EQ(wcscmp(path, replacementOutput), 0);
	if (replacementLoadFailure) {
		(void)snprintf(error, errorSize, "cannot read replacement fixture");
		return false;
	}
	if (replacementInput) {
		*out = *replacementInput;
	} else {
		memset(out, 0, sizeof *out);
		strcpy(out->teams[0].name, "Aston Villa");
	}
	FixtureTeam *team = &out->teams[expectedSide];
	memset(team, 0, sizeof *team);
	strcpy(team->name, expectedSide ? "Luton Town" : "Norwich City");
	strcpy(team->tactic, "New tactic");
	strcpy(team->formation, "4-2-3-1");
	team->playerCount = (FixtureNumber){.value = 1, .known = true};
	strcpy(team->players[0].name, "New player");
	team->slots[0].position = (FixtureNumber){.value = 1, .known = true};
	return true;
}

bool fixtureLoad_save(const wchar_t *input, const wchar_t *output, char *error, size_t errorSize) {
	ASSERT_INT_EQ(wcscmp(input, fileSaveInput), 0);
	if (binaryReplacement) {
		ASSERT_BOOL_EQ(files_hasExtension(output, L".json"), true);
		return files_write(output, "{\"decoded\":true}", 16);
	}
	ASSERT_INT_EQ(wcscmp(output, fileSaveOutput), 0);
	++fileSaves;
	ASSERT_BOOL_EQ(WaitForSingleObject(fileRelease, 5000) == WAIT_OBJECT_0, true);
	if (fileFailure) {
		(void)snprintf(error, errorSize, "Cannot save the fixture.");
		return false;
	}
	return CopyFileW(input, output, FALSE) != 0;
}

bool fixtureLoad_saveVenue(
	const wchar_t *input,
	const wchar_t *output,
	const FixtureNumber values[VENUE_FIELD_COUNT],
	char *error,
	size_t errorSize
) {
	if (!values) {
		return fixtureLoad_save(input, output, error, errorSize);
	}
	ByteBuffer json = {0}, edited = {0};
	bool ok =
		files_read(input, &json) &&
		fixtureData_writeVenue(buffer_string(&json), json.length, values, &edited, error, errorSize) &&
		files_write(output, edited.data, edited.length);
	buffer_free(&edited);
	buffer_free(&json);
	return ok;
}

bool fixtureLoad_saveEdits(
	const wchar_t *input,
	const wchar_t *output,
	const FixtureNumber values[VENUE_FIELD_COUNT],
	const FixturePlayerEdits *players,
	char *error,
	size_t errorSize
) {
	if (!fixtureData_hasPlayerEdits(players)) {
		return fixtureLoad_saveVenue(input, output, values, error, errorSize);
	}
	ByteBuffer json = {0}, edited = {0}, venue = {0};
	bool ok =
		files_read(input, &json) &&
		fixtureData_writePlayers(buffer_string(&json), json.length, players, &edited, error, errorSize);
	if (ok && values) {
		ok = fixtureData_writeVenue(
			buffer_string(&edited), edited.length, values, &venue, error, errorSize
		);
	}
	const ByteBuffer *result = values ? &venue : &edited;
	ok = ok && files_write(output, result->data, result->length);
	buffer_free(&venue);
	buffer_free(&edited);
	buffer_free(&json);
	return ok;
}
static void firstLine(HWND metadata, const wchar_t *expected) {
	wchar_t text[8192] = {0};
	ASSERT_BOOL_EQ(GetWindowTextW(metadata, text, 8192) > 0, true);
	text[wcscspn(text, L"\r\n")] = 0;
	ASSERT_INT_EQ(wcscmp(text, expected), 0);
}

static void checkFormat(HWND metadata, LONG start, LONG end, DWORD effects, COLORREF color) {
	CHARRANGE range = {.cpMin = start, .cpMax = end};
	SendMessageW(metadata, EM_EXSETSEL, 0, (LPARAM)&range);
	CHARFORMAT2W format = {.cbSize = sizeof format};
	SendMessageW(metadata, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&format);
	ASSERT_BOOL_EQ(
		(format.dwMask & (CFM_BOLD | CFM_COLOR | CFM_UNDERLINE | CFM_LINK)) ==
			(CFM_BOLD | CFM_COLOR | CFM_UNDERLINE | CFM_LINK),
		true
	);
	ASSERT_BOOL_EQ((format.dwEffects & (CFE_BOLD | CFE_UNDERLINE | CFE_LINK)) == effects, true);
	ASSERT_BOOL_EQ(format.crTextColor == color, true);
}

static void checkNotes(HWND metadata) {
	wchar_t text[8192] = {0};
	GETTEXTEX request = {.cb = sizeof text, .codepage = 1200};
	ASSERT_BOOL_EQ(SendMessageW(metadata, EM_GETTEXTEX, (WPARAM)&request, (LPARAM)text) > 0, true);
	const wchar_t *note = wcsstr(text, L"\rNOTE: ");
	const wchar_t *controlNote = wcsstr(text, L"\rNOTE 2: ");
	ASSERT_BOOL_EQ(note && controlNote && note < controlNote, true);
	if (!note || !controlNote) {
		return;
	}
	ASSERT_INT_EQ(
		wcscmp(
			controlNote,
			L"\rNOTE 2: AI/unknown control: assignments unmapped. Squad listed below; AI may replace "
			L"this tactic."
		),
		0
	);
	LONG start = (LONG)(note + 1 - text);
	checkFormat(metadata, start, start + 5, CFE_BOLD, GetSysColor(COLOR_WINDOWTEXT));
	start = (LONG)(controlNote + 1 - text);
	checkFormat(metadata, start, start + 7, CFE_BOLD, GetSysColor(COLOR_WINDOWTEXT));
	checkFormat(metadata, start + 7, (LONG)wcslen(text), 0, GetSysColor(COLOR_WINDOWTEXT));
}

static void checkContents(const wchar_t *path, const char *expected) {
	ByteBuffer contents = {0};
	ASSERT_BOOL_EQ(files_read(path, &contents), true);
	ASSERT_BOOL_EQ(contents.length == strlen(expected), true);
	if (contents.length && contents.length == strlen(expected)) {
		ASSERT_INT_EQ(memcmp(contents.data, expected, contents.length), 0);
	}
	buffer_free(&contents);
}

static bool controlVisible(HWND control) {
	return (GetWindowLongW(control, GWL_STYLE) & WS_VISIBLE) != 0;
}

// SWP_NOSENDCHANGING: otherwise Windows caps the window at the screen, too small at 144 dpi for some.
static void minimumSize(HWND window) {
	MINMAXINFO limits = {0};
	ASSERT_BOOL_EQ(windowProcedure(window, WM_GETMINMAXINFO, 0, (LPARAM)&limits) == 0, true);
	ASSERT_BOOL_EQ(
		SetWindowPos(
			window,
			NULL,
			0,
			0,
			limits.ptMinTrackSize.x,
			limits.ptMinTrackSize.y,
			SWP_NOMOVE | SWP_NOZORDER | SWP_NOSENDCHANGING
		),
		true
	);
}

static void changeTab(HWND window, WindowState *state, int tab) {
	TabCtrl_SetCurSel(state->tabs, tab);
	NMHDR notification = {.hwndFrom = state->tabs, .code = (UINT)TCN_SELCHANGE};
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&notification) == 0, true);
	for (unsigned i = 0; i < 2; ++i) {
		ASSERT_BOOL_EQ(controlVisible(state->fileButtons[i]), true);
	}
	for (unsigned i = 0; i < 2; ++i) {
		ASSERT_BOOL_EQ(controlVisible(state->headings[i]), tab == 0);
		ASSERT_BOOL_EQ(controlVisible(state->pitches[i]), tab == 0);
		ASSERT_BOOL_EQ(controlVisible(state->lists[i]), tab == 0);
		for (unsigned button = 0; button < PLAYER_BUTTON_COUNT; ++button) {
			ASSERT_BOOL_EQ(controlVisible(state->playerButtons[i][button]), tab == 0);
		}
		ASSERT_BOOL_EQ(controlVisible(state->swapButtons[i]), tab == 0);
	}
	for (unsigned i = 0; i < SIM_CONTROL_COUNT; ++i) {
		ASSERT_BOOL_EQ(controlVisible(state->simulation[i]), tab == 2);
	}
	for (unsigned i = 0; i < VENUE_FIELD_COUNT; ++i) {
		ASSERT_BOOL_EQ(controlVisible(state->venueLabels[i]), tab == 1);
		ASSERT_BOOL_EQ(controlVisible(state->venueInputs[i]), tab == 1);
	}
	for (unsigned side = 0; side < 2; ++side) {
		for (unsigned i = 0; i < TEAM_CONTROL_COUNT; ++i) {
			ASSERT_BOOL_EQ(
				controlVisible(state->teamControls[side][i]),
				tab == 0 && (i == TEAM_ICON ? !state->editingTeam[side] : state->editingTeam[side]) &&
					(i != TEAM_ERROR || GetWindowTextLengthW(state->teamControls[side][i]) > 0)
			);
		}
	}
}

static void checkTrainingVisible(HWND window, const WindowState *state) {
	for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
		ASSERT_BOOL_EQ(
			controlVisible(child),
			child == state->mainTabs || child == state->trainingPage || child == state->trainingSummary ||
				child == state->trainingPicker || child == state->trainingTabs ||
				child == state->trainingFileButtons[FILE_OPEN_BUTTON] ||
				child == state->trainingFileButtons[FILE_SAVE_BUTTON]
		);
	}
}

static void changeMainTab(HWND window, WindowState *state, int tab) {
	TabCtrl_SetCurSel(state->mainTabs, tab);
	NMHDR notification = {.hwndFrom = state->mainTabs, .code = (UINT)TCN_SELCHANGE};
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&notification) == 0, true);
	ASSERT_BOOL_EQ(controlVisible(state->mainTabs), true);
	ASSERT_BOOL_EQ(controlVisible(state->trainingPage), tab == 1);
	if (tab == 1) {
		checkTrainingVisible(window, state);
	}
}

static void checkMainTabs(HWND window, WindowState *state) {
	ASSERT_BOOL_EQ(GetWindow(state->mainTabs, GW_HWNDNEXT) == NULL, true);
	ASSERT_INT_EQ(TabCtrl_GetItemCount(state->mainTabs), 2);
	ASSERT_INT_EQ(TabCtrl_GetCurSel(state->mainTabs), 0);
	wchar_t text[32] = {0};
	TCITEMW tab = {.mask = TCIF_TEXT, .pszText = text, .cchTextMax = 32};
	ASSERT_BOOL_EQ(SendMessageW(state->mainTabs, TCM_GETITEMW, 0, (LPARAM)&tab), true);
	ASSERT_INT_EQ(wcscmp(text, L"Match"), 0);
	ASSERT_BOOL_EQ(SendMessageW(state->mainTabs, TCM_GETITEMW, 1, (LPARAM)&tab), true);
	ASSERT_INT_EQ(wcscmp(text, L"Training"), 0);
	ASSERT_BOOL_EQ(GetWindowLongW(state->mainTabs, GWL_STYLE) & WS_TABSTOP, true);
	ASSERT_BOOL_EQ((HFONT)SendMessageW(state->mainTabs, WM_GETFONT, 0, 0) == state->font, true);
	ASSERT_BOOL_EQ(SetWindowTextW(state->simulation[SIM_SEEDS], L"1,4-7"), true);
	for (int inner = 0; inner < 3; ++inner) {
		changeTab(window, state, inner);
		changeMainTab(window, state, 1);
		layout(window, state);
		ASSERT_INT_EQ(TabCtrl_GetCurSel(state->tabs), inner);
		changeMainTab(window, state, 0);
		ASSERT_BOOL_EQ(controlVisible(state->metadata) && controlVisible(state->tabs), true);
		ASSERT_INT_EQ(TabCtrl_GetCurSel(state->tabs), inner);
		changeTab(window, state, inner);
		ASSERT_BOOL_EQ(GetWindowTextW(state->simulation[SIM_SEEDS], text, 32) > 0, true);
		ASSERT_INT_EQ(wcscmp(text, L"1,4-7"), 0);
	}
	ASSERT_BOOL_EQ(SetWindowTextW(state->simulation[SIM_SEEDS], L""), true);
	changeTab(window, state, 0);
	state->editingTeam[0] = true;
	ASSERT_BOOL_EQ(SetWindowTextW(state->teamControls[0][TEAM_ERROR], L"Replacement failed"), true);
	selectTab(state);
	changeMainTab(window, state, 1);
	teamError(window, state, 0, "Replacement failed");
	ASSERT_BOOL_EQ(controlVisible(state->teamControls[0][TEAM_ERROR]), false);
	MSG key = {.hwnd = state->mainTabs, .message = WM_KEYDOWN, .wParam = VK_ESCAPE};
	ASSERT_BOOL_EQ(handleKey(window, state, &key), false);
	ASSERT_BOOL_EQ(state->editingTeam[0], true);
	changeMainTab(window, state, 0);
	ASSERT_BOOL_EQ(controlVisible(state->teamControls[0][TEAM_INPUT]), true);
	ASSERT_BOOL_EQ(controlVisible(state->teamControls[0][TEAM_ERROR]), true);
	state->editingTeam[0] = false;
	ASSERT_BOOL_EQ(SetWindowTextW(state->teamControls[0][TEAM_ERROR], L""), true);
	selectTab(state);
}

static void clickSimulate(HWND window, WindowState *state) {
	ASSERT_BOOL_EQ(
		windowProcedure(
			window, WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), (LPARAM)state->simulation[SIM_SUBMIT]
		) == 0,
		true
	);
}

static void simulationProgress(HWND window, UINT completed, UINT total, UINT homeWins, UINT draws) {
	ASSERT_BOOL_EQ(
		windowProcedure(
			window,
			HARNESS_PROGRESS_MESSAGE,
			(WPARAM)((uint64_t)homeWins << 32 | completed),
			(LPARAM)((uint64_t)draws << 32 | total)
		) == 0,
		true
	);
}

static void checkSimulationSummary(const WindowState *state, const wchar_t *expected) {
	wchar_t text[256] = {0};
	ASSERT_BOOL_EQ(GetWindowTextW(state->simulation[SIM_SUMMARY], text, 256) > 0, true);
	ASSERT_INT_EQ(wcscmp(text, expected), 0);
}

static RECT controlBounds(HWND window, HWND control) {
	RECT bounds = {0};
	ASSERT_BOOL_EQ(GetWindowRect(control, &bounds), true);
	MapWindowPoints(NULL, window, (POINT *)&bounds, 2);
	return bounds;
}

static void checkFileButtonLayout(HWND window, const WindowState *state) {
	RECT metadata = controlBounds(window, state->metadata);
	RECT text = {0};
	SendMessageW(state->metadata, EM_GETRECT, 0, (LPARAM)&text);
	MapWindowPoints(state->metadata, window, (POINT *)&text, 2);
	RECT previous = text;
	for (unsigned i = 0; i < 2; ++i) {
		RECT button = controlBounds(window, state->fileButtons[i]);
		ASSERT_BOOL_EQ(button.left > previous.right && button.right < metadata.right, true);
		ASSERT_BOOL_EQ(button.top > metadata.top && button.bottom < metadata.bottom, true);
		ASSERT_INT_EQ(button.right - button.left, scaled(state, 78));
		ASSERT_INT_EQ(button.bottom - button.top, scaled(state, 26));
		ASSERT_BOOL_EQ(
			(HFONT)SendMessageW(state->fileButtons[i], WM_GETFONT, 0, 0) == state->font, true
		);
		previous = button;
	}
}

static void checkPageLayout(HWND window, const WindowState *state) {
	checkFileButtonLayout(window, state);
	RECT client = {0};
	ASSERT_BOOL_EQ(GetClientRect(window, &client), true);
	RECT mainTabs = controlBounds(window, state->mainTabs);
	ASSERT_INT_EQ(mainTabs.left, scaled(state, 12));
	ASSERT_INT_EQ(mainTabs.top, scaled(state, 12));
	ASSERT_INT_EQ(mainTabs.right, client.right - scaled(state, 12));
	ASSERT_INT_EQ(mainTabs.bottom, client.bottom - scaled(state, 12));
	RECT match = {0};
	ASSERT_BOOL_EQ(GetClientRect(state->mainTabs, &match), true);
	TabCtrl_AdjustRect(state->mainTabs, FALSE, &match);
	MapWindowPoints(state->mainTabs, window, (POINT *)&match, 2);
	RECT metadata = controlBounds(window, state->metadata);
	ASSERT_BOOL_EQ(metadata.left > match.left && metadata.right < match.right, true);
	ASSERT_BOOL_EQ(metadata.top > match.top && metadata.bottom < match.bottom, true);
	RECT tabs = controlBounds(window, state->tabs);
	ASSERT_BOOL_EQ(tabs.left > match.left && tabs.right < match.right, true);
	ASSERT_BOOL_EQ(tabs.top > metadata.bottom, true);
	ASSERT_BOOL_EQ(
		tabs.bottom == match.bottom - scaled(state, state->simulationThread ? 24 : 12), true
	);
	RECT page = {0};
	ASSERT_BOOL_EQ(GetClientRect(state->tabs, &page), true);
	TabCtrl_AdjustRect(state->tabs, FALSE, &page);
	MapWindowPoints(state->tabs, window, (POINT *)&page, 2);
	HWND contents[] = {state->headings[0],
		state->headings[1],
		state->playerButtons[0][PLAYER_HAPPINESS],
		state->playerButtons[0][PLAYER_CONDITION],
		state->playerButtons[1][PLAYER_HAPPINESS],
		state->playerButtons[1][PLAYER_CONDITION],
		state->swapButtons[0],
		state->swapButtons[1],
		state->lists[0],
		state->lists[1],
		state->simulation[SIM_THREADS_LABEL],
		state->simulation[SIM_SEEDS_LABEL],
		state->simulation[SIM_SEEDS],
		state->simulation[SIM_SUMMARY],
		state->simulation[SIM_STATUS]};
	for (unsigned i = 0; i < sizeof contents / sizeof contents[0]; ++i) {
		RECT bounds = controlBounds(window, contents[i]);
		ASSERT_BOOL_EQ(bounds.left > page.left && bounds.right < page.right, true);
		ASSERT_BOOL_EQ(bounds.top >= page.top && bounds.bottom < page.bottom, true);
	}
	RECT seeds = controlBounds(window, state->simulation[SIM_SEEDS]);
	ASSERT_BOOL_EQ(seeds.right - seeds.left == scaled(state, 220), true);
	RECT seedLabel = controlBounds(window, state->simulation[SIM_SEEDS_LABEL]);
	ASSERT_BOOL_EQ(seedLabel.right - seedLabel.left == scaled(state, 180), true);
	ASSERT_BOOL_EQ(seedLabel.right < seeds.left, true);
	RECT threads = controlBounds(window, state->simulation[SIM_THREADS_LABEL]);
	ASSERT_BOOL_EQ(threads.right - threads.left == scaled(state, 180), true);
	RECT submit = controlBounds(window, state->simulation[SIM_SUBMIT]);
	RECT summary = controlBounds(window, state->simulation[SIM_SUMMARY]);
	RECT status = controlBounds(window, state->simulation[SIM_STATUS]);
	ASSERT_BOOL_EQ(summary.top > submit.bottom && status.top > summary.bottom, true);
	RECT progress = controlBounds(window, state->progress);
	ASSERT_BOOL_EQ(progress.left == match.left && progress.right == match.right, true);
	ASSERT_BOOL_EQ(
		progress.bottom == match.bottom && progress.bottom - progress.top == scaled(state, 12), true
	);
}

static unsigned trainingIndex(const char *id) {
	for (unsigned i = 0; i < TRAINING_FIELD_COUNT; ++i) {
		if (strcmp(trainingFields[i].id, id) == 0) {
			return i;
		}
	}
	ASSERT_BOOL_EQ(false, true);
	return 0;
}

static bool contains(RECT outer, RECT inner) {
	return inner.left > outer.left && inner.right < outer.right && inner.top > outer.top &&
				 inner.bottom < outer.bottom;
}

static int controlWidth(HWND parent, HWND control) {
	RECT bounds = controlBounds(parent, control);
	return bounds.right - bounds.left;
}

static void checkTrainingFields(void) {
	ASSERT_INT_EQ(TRAINING_FIELD_COUNT, 165);
	unsigned ratings[TRAINING_COLUMN_LIMIT] = {0};
	for (unsigned i = 0; i < TRAINING_FIELD_COUNT; ++i) {
		ASSERT_INT_EQ(trainingIndex(trainingFields[i].id), i);
		ASSERT_BOOL_EQ(wcschr(trainingFields[i].label, L'_') == NULL, true);
		ASSERT_BOOL_EQ(trainingFields[i].section < TRAINING_SECTION_COUNT, true);
		ASSERT_BOOL_EQ(trainingFields[i].column < TRAINING_COLUMN_LIMIT, true);
		if (trainingFields[i].section == SECTION_RATINGS) {
			++ratings[trainingFields[i].column];
		}
	}
	// Positions, then goalkeeping, technical (with the feet), mental (with most hidden attributes) and
	// physical (with injury proneness): all 69 ratings.
	static const unsigned expected[] = {15, 11, 16, 18, 9};
	for (unsigned column = 0; column < TRAINING_COLUMN_LIMIT; ++column) {
		ASSERT_INT_EQ(ratings[column], expected[column]);
	}
	ASSERT_INT_EQ(trainingFields[trainingIndex("ratings.left_foot")].column, 2);
	ASSERT_INT_EQ(trainingFields[trainingIndex("ratings.injury_proneness")].column, 4);
	ASSERT_INT_EQ(trainingFields[trainingIndex("ratings.versatility")].column, 3);
}

// Every input reaches the file: person_uid, a schedule slot, or a table field's value, and every
// table field has all its values on the form.
static void checkTrainingTargets(const WindowState *state) {
	unsigned covered[DEVELOPMENT_FIELD_COUNT] = {0};
	unsigned sessions = 0;
	unsigned uniqueIds = 0;
	for (unsigned i = 0; i < TRAINING_FIELD_COUNT; ++i) {
		const TrainingTarget *target = &state->trainingTargets[i];
		if (target->field) {
			ASSERT_BOOL_EQ(target->key < developmentFormat_size(target->field), true);
			++covered[target->field - developmentFields];
		} else {
			sessions += target->session;
			uniqueIds += !target->session;
		}
	}
	ASSERT_INT_EQ(sessions, DEVELOPMENT_SCHEDULE_SESSIONS);
	ASSERT_INT_EQ(uniqueIds, 1);
	for (unsigned i = 0; i < DEVELOPMENT_FIELD_COUNT; ++i) {
		const DevelopmentField *field = &developmentFields[i];
		bool map = field->kind == DEVELOPMENT_RATINGS || field->kind == DEVELOPMENT_CATEGORIES;
		size_t expected = map ? developmentFormat_size(field) : 1;
		ASSERT_BOOL_EQ(covered[i] == expected, true);
	}
	ASSERT_BOOL_EQ(state->trainingTargets[trainingIndex("schedule.week1.day3.slot2")].key == 7, true);
	ASSERT_BOOL_EQ(state->trainingTargets[trainingIndex("training_focus")].choices == &focusChoices, true);
	ASSERT_BOOL_EQ(
		state->trainingTargets[trainingIndex("training_intensity")].choices == &intensityChoices, true
	);
}

static void inputText(const WindowState *state, const char *id, wchar_t *out) {
	out[0] = 0;
	GetWindowTextW(state->trainingInputs[trainingIndex(id)], out, 64);
}

static void checkInput(const WindowState *state, const char *id, const wchar_t *expected) {
	wchar_t text[64];
	inputText(state, id, text);
	ASSERT_INT_EQ(wcscmp(text, expected), 0);
}

// Clicks "Use in-game schedule?".
static void clickInGame(const WindowState *state) {
	bool ticked = inGameSchedule(state);
	SendMessageW(state->trainingInGame, BM_SETCHECK, ticked ? BST_UNCHECKED : BST_CHECKED, 0);
	SendMessageW(state->trainingContent, WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), (LPARAM)state->trainingInGame);
}

static bool slotsVisible(const WindowState *state) {
	return controlVisible(state->trainingInputs[trainingIndex("schedule.week1.day1.slot1")]) &&
				 controlVisible(state->trainingHeadings[SECTION_SCHEDULE][0]) &&
				 controlVisible(state->trainingRest);
}

// "Set all to Rest" fills every slot, set or blank, and marks the form unsaved.
static void checkRestButton(WindowState *state) {
	unsigned firstSlot = trainingIndex("schedule.week1.day1.slot1");
	ASSERT_BOOL_EQ(SendMessageW(state->trainingInputs[firstSlot], CB_SETCURSEL, 1, 0) == 1, true);
	state->trainingDirty = false;
	SendMessageW(state->trainingRest, BM_CLICK, 0, 0);
	ASSERT_BOOL_EQ(state->trainingDirty, true);
	for (unsigned i = 0; i < TRAINING_FIELD_COUNT; ++i) {
		if (state->trainingTargets[i].session) {
			checkInput(state, trainingFields[i].id, L"Team Rest");
		}
	}
}

// Removes the first `part` from `text`; false if it is not there.
static bool cutText(char *text, const char *part) {
	char *at = strstr(text, part);
	if (at) {
		memmove(at, at + strlen(part), strlen(at + strlen(part)) + 1);
	}
	return at != NULL;
}

// Save refuses `value` in input `id`, naming it, and writes nothing.
static void checkRefused(
	HWND window,
	WindowState *state,
	const char *id,
	const wchar_t *value,
	const wchar_t *expected,
	const wchar_t *path
) {
	HWND input = state->trainingInputs[trainingIndex(id)];
	wchar_t original[64];
	inputText(state, id, original);
	if (state->trainingTargets[trainingIndex(id)].session) {
		SendMessageW(input, CB_SETCURSEL, (WPARAM)-1, 0);
	} else {
		ASSERT_BOOL_EQ(SetWindowTextW(input, value), true);
	}
	int errors = errorMessages;
	ASSERT_BOOL_EQ(saveDevelopment(window, state, path), false);
	ASSERT_INT_EQ(errorMessages, errors + 1);
	ASSERT_INT_EQ(wcscmp(lastError, expected), 0);
	ASSERT_BOOL_EQ(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES, true);
	if (state->trainingTargets[trainingIndex(id)].session) {
		SendMessageW(input, CB_SETCURSEL, (WPARAM)SendMessageW(input, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)original), 0);
	} else {
		ASSERT_BOOL_EQ(SetWindowTextW(input, original), true);
	}
}

// Presses Enter in the player search, or picks list item `item` (unless negative), and waits for
// the export it starts.
static void searchPlayer(HWND window, WindowState *state, const wchar_t *typed, int item) {
	unsigned exports = developmentExports;
	if (item < 0) {
		ASSERT_BOOL_EQ(SetWindowTextW(state->trainingPicker, typed), true);
		MSG key = {.hwnd = state->trainingPicker, .message = WM_KEYDOWN, .wParam = VK_RETURN};
		ASSERT_BOOL_EQ(handleKey(window, state, &key), true);
	} else {
		ASSERT_BOOL_EQ(SendMessageW(state->trainingPicker, CB_SETCURSEL, (WPARAM)item, 0) == item, true);
		WPARAM command = MAKEWPARAM(0, CBN_SELENDOK);
		ASSERT_BOOL_EQ(windowProcedure(window, WM_COMMAND, command, (LPARAM)state->trainingPicker) == 0, true);
	}
	if (!state->developmentThread) {
		return; // refused before exporting
	}
	ASSERT_BOOL_EQ(IsWindowEnabled(state->trainingPicker), false);
	ASSERT_BOOL_EQ(WaitForSingleObject(state->developmentThread, 5000) == WAIT_OBJECT_0, true);
	checkDevelopment(window, state);
	ASSERT_BOOL_EQ(state->developmentThread == NULL && IsWindowEnabled(state->trainingPicker), true);
	ASSERT_INT_EQ(developmentExports, exports + 1);
}

// The player search lists players by name, exports the one picked (or whose ID is typed) to the
// temp directory, and opens that file as Open would.
static void checkTrainingSearch(HWND window, WindowState *state, const wchar_t *sample) {
	RECT picker = controlBounds(window, state->trainingPicker);
	RECT open = controlBounds(window, state->trainingFileButtons[FILE_OPEN_BUTTON]);
	RECT form = controlBounds(window, state->trainingPage);
	RECT tabs = controlBounds(window, state->trainingTabs);
	ASSERT_BOOL_EQ(picker.left == form.left + scaled(state, 12) && open.bottom < tabs.top, true);
	ASSERT_BOOL_EQ(picker.top > tabs.top && picker.bottom < form.top, true);
	ASSERT_BOOL_EQ(
		GetNextDlgTabItem(window, state->trainingTabs, FALSE) == state->trainingPicker, true
	);
	WPARAM focus = MAKEWPARAM(0, CBN_SETFOCUS);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_COMMAND, focus, (LPARAM)state->trainingPicker) == 0, true);
	if (state->playersThread) {
		ASSERT_BOOL_EQ(WaitForSingleObject(state->playersThread, 5000) == WAIT_OBJECT_0, true);
		checkPlayers(window, state);
	}
	ASSERT_BOOL_EQ(state->players != NULL, true);
	ASSERT_BOOL_EQ(SetWindowTextW(state->trainingPicker, L"degaard"), true);
	filterTrainingPlayers(state, false);
	ASSERT_INT_EQ((int)SendMessageW(state->trainingPicker, CB_GETCOUNT, 0, 0), 2);

	int errors = errorMessages;
	developmentExport = NULL;
	searchPlayer(window, state, L"404", -1);
	ASSERT_INT_EQ(errorMessages, errors + 1);
	ASSERT_INT_EQ(
		wcscmp(lastError, L"Cannot export the player's development values: error: no person with unique ID 404"),
		0
	);
	unsigned exports = developmentExports;
	searchPlayer(window, state, L"Arsenal", -1);
	ASSERT_INT_EQ(developmentExports, exports);
	ASSERT_INT_EQ(errorMessages, errors + 2);
	ASSERT_BOOL_EQ(wcsstr(lastError, L"Choose a player from the list") == lastError, true);

	developmentExport = sample;
	ASSERT_BOOL_EQ(SetWindowTextW(state->trainingPicker, L"degaard"), true);
	filterTrainingPlayers(state, false);
	wchar_t label[PLAYER_LABEL_LENGTH] = L"";
	ASSERT_BOOL_EQ(SendMessageW(state->trainingPicker, CB_GETLBTEXT, 0, (LPARAM)label) > 0, true);
	wchar_t id[SWAP_ID_LENGTH] = L"";
	ASSERT_BOOL_EQ(listedId(state->players, state->playerCount, label, id, SWAP_ID_LENGTH), true);
	searchPlayer(window, state, NULL, 0);
	ASSERT_INT_EQ(wcscmp(developmentPerson, id), 0);
	ASSERT_BOOL_EQ(state->trainingTemporary, true);
	firstLine(state->trainingSummary, L"This development object is not saved. Click here to export it.");
	wchar_t expected[HARNESS_PATH_LENGTH];
	wchar_t temporary[HARNESS_PATH_LENGTH];
	ASSERT_BOOL_EQ(GetTempPathW(HARNESS_PATH_LENGTH, temporary) > 0, true);
	(void)swprintf(expected, HARNESS_PATH_LENGTH, L"%lsfm24-development-%ls.json", temporary, id);
	ASSERT_INT_EQ(wcscmp(state->trainingPath, expected), 0);
	checkInput(state, "current_ability", L"99");
	ASSERT_BOOL_EQ(state->trainingDirty, false);
	ASSERT_BOOL_EQ(DeleteFileW(expected), true);

	// Unsaved edits are kept unless discarded.
	ASSERT_BOOL_EQ(SetWindowTextW(state->trainingInputs[trainingIndex("current_ability")], L"120"), true);
	unsigned prompts = discardPrompts;
	discardAnswer = IDNO;
	searchPlayer(window, state, L"2002", -1);
	ASSERT_INT_EQ(discardPrompts, prompts + 1);
	checkInput(state, "current_ability", L"120");
	ASSERT_INT_EQ(wcscmp(developmentPerson, L"2002"), 0);
	(void)swprintf(expected, HARNESS_PATH_LENGTH, L"%lsfm24-development-2002.json", temporary);
	ASSERT_BOOL_EQ(DeleteFileW(expected), true);
	discardAnswer = IDYES;
	searchPlayer(window, state, L"2002", -1);
	checkInput(state, "current_ability", L"99");
	ASSERT_BOOL_EQ(DeleteFileW(expected), true);
	discardAnswer = IDNO;
	developmentExport = NULL;
	ASSERT_BOOL_EQ(SetWindowTextW(state->trainingPicker, L""), true);
	// The swap prompt's checks expect the list unloaded.
	freeChoices(state->players, state->playerCount);
	state->players = NULL;
	state->playerCount = 0;
	setTrainingCue(state);
}

// The summary's link exports the unsaved tab as {person_uid}-{timestamp}.json in the working
// directory, never overwriting a file.
static void checkDevelopmentExport(HWND window, WindowState *state, const wchar_t *directory) {
	wchar_t original[HARNESS_PATH_LENGTH];
	ASSERT_BOOL_EQ(GetCurrentDirectoryW(HARNESS_PATH_LENGTH, original) > 0, true);
	ASSERT_BOOL_EQ(SetCurrentDirectoryW(directory), true);
	HWND summary = state->trainingSummary;
	firstLine(summary, L"This development object is not saved. Click here to export it.");
	LONG linkStart = (LONG)wcslen(developmentUnsaved);
	LONG linkEnd = linkStart + (LONG)wcslen(exportLink);
	checkFormat(summary, 0, linkStart, CFE_BOLD, RGB(255, 0, 0));
	checkFormat(summary, linkStart, linkEnd, CFE_LINK | CFE_UNDERLINE, RGB_BLUE);
	checkFormat(summary, linkEnd, linkEnd + 13, 0, GetSysColor(COLOR_WINDOWTEXT));
	ENLINK link = {.nmhdr = {.hwndFrom = summary, .code = EN_LINK}, .msg = WM_LBUTTONUP};
	int errors = errorMessages;
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&link) == 1, true);
	ASSERT_BOOL_EQ(!state->trainingDirty && errorMessages == errors, true);
	ASSERT_INT_EQ(wcscmp(state->trainingPath, L"2000147523-12345.json"), 0);
	firstLine(summary, L"Viewing development: 2000147523-12345.json");
	checkFormat(summary, 21, 42, CFE_BOLD, GetSysColor(COLOR_WINDOWTEXT));
	ASSERT_BOOL_EQ(fileMissing(L"2000147523-12345.json"), false);
	// Edited again within the same second, an export would overwrite it.
	wchar_t height[64];
	inputText(state, "height", height);
	ASSERT_BOOL_EQ(SetWindowTextW(state->trainingInputs[trainingIndex("height")], height), true);
	ASSERT_BOOL_EQ(state->trainingDirty, true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&link) == 1, true);
	ASSERT_INT_EQ(errorMessages, errors + 1);
	ASSERT_INT_EQ(wcscmp(lastError, L"Cannot export: 2000147523-12345.json already exists. No file was overwritten."), 0);
	ASSERT_BOOL_EQ(state->trainingDirty, true);
	ASSERT_BOOL_EQ(DeleteFileW(L"2000147523-12345.json"), true);
	ASSERT_BOOL_EQ(SetCurrentDirectoryW(original), true);
}

// Blank inputs leave their fields out of the file: a value and a whole map. Blank slots rest,
// unless "Use in-game schedule?" is ticked, which leaves the schedule out. The additional focus and training intensity are written by ID. A focus the viewer has no name
// for is refused; an intensity it has none for, or none at all, opens as Normal.
static void checkBlankDevelopment(HWND window, WindowState *state, const wchar_t *path) {
	HWND focus = state->trainingInputs[trainingIndex("training_focus")];
	HWND intensity = state->trainingInputs[trainingIndex("training_intensity")];
	ASSERT_BOOL_EQ(SendMessageW(focus, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)L"Shooting") >= 0, true);
	ASSERT_BOOL_EQ(SendMessageW(intensity, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)L"Double") >= 0, true);
	HWND role = state->trainingInputs[trainingIndex("training_role")];
	ASSERT_BOOL_EQ(
		SendMessageW(role, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)L"ST (C) - False Nine (Support)") >= 0, true
	);
	ASSERT_BOOL_EQ(SetWindowTextW(state->trainingInputs[trainingIndex("height")], L""), true);
	for (unsigned i = 0; i < TRAINING_FIELD_COUNT; ++i) {
		const TrainingTarget *target = &state->trainingTargets[i];
		if (target->session) {
			ASSERT_BOOL_EQ(SendMessageW(state->trainingInputs[i], CB_SETCURSEL, 0, 0) == 0, true);
		} else if (target->field == &developmentFields[DEVELOPMENT_COACH_WORKLOAD]) {
			ASSERT_BOOL_EQ(SetWindowTextW(state->trainingInputs[i], L""), true);
		}
	}
	ASSERT_BOOL_EQ(saveDevelopment(window, state, path), true);
	ByteBuffer written = {0};
	ASSERT_BOOL_EQ(files_read(path, &written), true);
	const char *text = buffer_string(&written);
	ASSERT_BOOL_EQ(strstr(text, "\"name\": \"height\"") == NULL, true);
	ASSERT_BOOL_EQ(strstr(text, "\"name\": \"coach_workload\"") == NULL, true);
	ASSERT_BOOL_EQ(strstr(text, "\"day1.slot1\": \"Team Rest\"") != NULL, true);
	ASSERT_BOOL_EQ(strstr(text, "\"day7.slot3\": \"Team Rest\"") != NULL, true);
	ASSERT_BOOL_EQ(strstr(text, "\"name\": \"weight\"") != NULL, true);
	ASSERT_BOOL_EQ(strstr(text, "{\"name\": \"training_focus\", \"u8\": 15}") != NULL, true);
	ASSERT_BOOL_EQ(strstr(text, "{\"name\": \"training_intensity\", \"u8\": 2}") != NULL, true);
	ASSERT_BOOL_EQ(strstr(text, "{\"name\": \"training_role\", \"u16\": 49289}") != NULL, true); // 0xc089
	buffer_free(&written);
	ASSERT_BOOL_EQ(openDevelopment(window, state, path), true);
	checkInput(state, "schedule.week1.day1.slot1", L"Team Rest");
	ASSERT_BOOL_EQ(!inGameSchedule(state) && slotsVisible(state), true);
	clickInGame(state);
	ASSERT_BOOL_EQ(saveDevelopment(window, state, path), true);
	ASSERT_BOOL_EQ(files_read(path, &written), true);
	ASSERT_BOOL_EQ(strstr(buffer_string(&written), "\"name\": \"schedule.week1\"") == NULL, true);
	buffer_free(&written);
	ASSERT_BOOL_EQ(openDevelopment(window, state, path), true);
	ASSERT_BOOL_EQ(inGameSchedule(state) && !slotsVisible(state), true);
	checkInput(state, "height", L"");
	checkInput(state, "coach_workload.attacking", L"");
	checkInput(state, "schedule.week1.day1.slot1", L"");
	checkInput(state, "weight", L"68");
	checkInput(state, "training_focus", L"Shooting");
	checkInput(state, "training_intensity", L"Double");
	checkInput(state, "training_role", L"ST (C) - False Nine (Support)");
	ASSERT_BOOL_EQ(SendMessageW(focus, CB_SETCURSEL, 1, 0) == 1, true);
	ASSERT_BOOL_EQ(saveDevelopment(window, state, path), true);
	ASSERT_BOOL_EQ(files_read(path, &written), true);
	text = buffer_string(&written);
	ASSERT_BOOL_EQ(strstr(text, "{\"name\": \"training_focus\", \"u8\": 255}") != NULL, true);
	buffer_free(&written);
	ASSERT_BOOL_EQ(openDevelopment(window, state, path), true);
	checkInput(state, "training_focus", L"None");
	static const char unnamed[] =
		"{\"format\": \"fm24-development/1\", \"fields\": [{\"name\": \"training_focus\", \"u8\": 27}]}";
	ASSERT_BOOL_EQ(files_write(path, unnamed, sizeof unnamed - 1), true);
	int errors = errorMessages;
	ASSERT_BOOL_EQ(openDevelopment(window, state, path), false);
	ASSERT_INT_EQ(errorMessages, errors + 1);
	ASSERT_INT_EQ(
		wcscmp(lastError, L"Cannot open the development file: training_focus is 27, which the viewer cannot show"),
		0
	);
	checkInput(state, "training_focus", L"None");
	static const char *const unlisted[] = {
		"{\"format\": \"fm24-development/1\", \"fields\": [{\"name\": \"training_intensity\", \"u8\": 7}]}",
		"{\"format\": \"fm24-development/1\", \"fields\": [{\"name\": \"training_intensity\", \"u8\": 0}]}",
		"{\"format\": \"fm24-development/1\", \"fields\": [{\"name\": \"height\", \"u16\": 180}]}"};
	for (unsigned i = 0; i < sizeof unlisted / sizeof unlisted[0]; ++i) {
		ASSERT_BOOL_EQ(SendMessageW(intensity, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)L"Half") >= 0, true);
		ASSERT_BOOL_EQ(files_write(path, unlisted[i], strlen(unlisted[i])), true);
		ASSERT_BOOL_EQ(openDevelopment(window, state, path), true);
		checkInput(state, "training_intensity", L"Normal");
	}
	ASSERT_BOOL_EQ(DeleteFileW(path), true);
}

static void clickDevelop(HWND window, WindowState *state) {
	ASSERT_BOOL_EQ(
		windowProcedure(
			window, WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), (LPARAM)state->develop[DEVELOP_SUBMIT]
		) == 0,
		true
	);
	if (state->developThread) {
		ASSERT_BOOL_EQ(WaitForSingleObject(state->developThread, 5000) == WAIT_OBJECT_0, true);
		ASSERT_BOOL_EQ(checkTimer(window, state, DEVELOP_TIMER), true);
	}
}

// The Simulation tab checks its months and seeds, then runs develop on a temporary copy of the
// form's values, writing the CSV beside the open development file `path`.
static void checkTrainingSimulation(HWND window, WindowState *state, const wchar_t *path) {
	NMHDR notification = {.hwndFrom = state->trainingTabs, .code = (UINT)TCN_SELCHANGE};
	TabCtrl_SetCurSel(state->mainTabs, 1);
	TabCtrl_SetCurSel(state->trainingTabs, 1);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&notification) == 0, true);
	for (unsigned i = 0; i < DEVELOP_CONTROL_COUNT; ++i) {
		ASSERT_BOOL_EQ(controlVisible(state->develop[i]), true);
	}
	wchar_t text[HARNESS_PATH_LENGTH + 64] = {0};
	ASSERT_BOOL_EQ(GetWindowTextW(state->develop[DEVELOP_MONTHS], text, 16) > 0, true);
	ASSERT_INT_EQ(wcscmp(text, L"12"), 0);
	ASSERT_BOOL_EQ(SendMessageW(state->develop[DEVELOP_PER_SEED], BM_GETCHECK, 0, 0) == BST_CHECKED, false);
	unsigned calls = developCalls;
	clickDevelop(window, state);
	ASSERT_INT_EQ(wcscmp(lastError, L"Enter a seed pattern such as 1, 42, 1-100, 1,3,5 or 1,4,7-70."), 0);
	ASSERT_BOOL_EQ(SetWindowTextW(state->develop[DEVELOP_SEEDS], L"1-100"), true);
	ASSERT_BOOL_EQ(SetWindowTextW(state->develop[DEVELOP_MONTHS], L"601"), true);
	clickDevelop(window, state);
	ASSERT_INT_EQ(wcscmp(lastError, L"Number of months must be between 1 and 600."), 0);
	ASSERT_INT_EQ(developCalls, calls);

	ASSERT_BOOL_EQ(SetWindowTextW(state->develop[DEVELOP_MONTHS], L"24"), true);
	SendMessageW(state->develop[DEVELOP_PER_SEED], BM_SETCHECK, BST_CHECKED, 0);
	developResult = 0;
	clickDevelop(window, state);
	ASSERT_INT_EQ(developCalls, calls + 1);
	wchar_t output[HARNESS_PATH_LENGTH];
	(void)swprintf(output, HARNESS_PATH_LENGTH, L"%ls", path);
	wcscpy(wcsrchr(output, L'.'), L".csv");
	ASSERT_BOOL_EQ(files_hasExtension(developArguments[1], L".json") && developInputHasPlayer, true);
	ASSERT_BOOL_EQ(GetFileAttributesW(developArguments[1]) == INVALID_FILE_ATTRIBUTES, true);
	ASSERT_INT_EQ(wcscmp(developArguments[2], L"24"), 0);
	ASSERT_INT_EQ(wcscmp(developArguments[3], L"1-100"), 0);
	ASSERT_INT_EQ(wcscmp(developArguments[4], output), 0);
	ASSERT_INT_EQ(wcscmp(developArguments[5], L"--per-seed-breakdown"), 0);
	GetWindowTextW(state->develop[DEVELOP_STATUS], text, HARNESS_PATH_LENGTH + 64);
	wchar_t expected[HARNESS_PATH_LENGTH + 64];
	(void)swprintf(expected, HARNESS_PATH_LENGTH + 64, L"Simulation complete. Results were saved to %ls.", output);
	ASSERT_INT_EQ(wcscmp(text, expected), 0);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->develop[DEVELOP_SUBMIT]) && IsWindowEnabled(state->trainingPicker), true);

	SendMessageW(state->develop[DEVELOP_PER_SEED], BM_SETCHECK, BST_UNCHECKED, 0);
	developResult = 1;
	clickDevelop(window, state);
	ASSERT_INT_EQ(developCalls, calls + 2);
	ASSERT_INT_EQ(wcscmp(developArguments[5], L""), 0);
	ASSERT_INT_EQ(wcscmp(lastError, L"Cannot simulate the player's development: error: FM24 is not running"), 0);
	developResult = 0;

	// A refused value shows the Player tab with the caret in it.
	HWND fatigue = state->trainingInputs[trainingIndex("fatigue")];
	GetWindowTextW(fatigue, text, 32);
	ASSERT_BOOL_EQ(SetWindowTextW(fatigue, L"-4x"), true);
	clickDevelop(window, state);
	ASSERT_INT_EQ(developCalls, calls + 2);
	ASSERT_INT_EQ(TabCtrl_GetCurSel(state->trainingTabs), 0);
	ASSERT_BOOL_EQ(controlVisible(state->trainingPage) && !controlVisible(state->develop[DEVELOP_SUBMIT]), true);
	ASSERT_BOOL_EQ(SetWindowTextW(fatigue, text), true);
	state->trainingDirty = false;
	(void)setTrainingSummary(state);
}

static bool fileHas(const wchar_t *path, const char *part) {
	ByteBuffer text = {0};
	bool found = files_read(path, &text) && strstr(buffer_string(&text), part) != NULL;
	buffer_free(&text);
	return found;
}

// Types `text` into the match points box, notifying the window as the edit would.
static void typePoints(HWND window, WindowState *state, const wchar_t *text) {
	ASSERT_BOOL_EQ(SetWindowTextW(state->develop[DEVELOP_POINTS], text), true);
	windowProcedure(window, WM_COMMAND, MAKEWPARAM(0, EN_CHANGE), (LPARAM)state->develop[DEVELOP_POINTS]);
}

// Save writes back the planning entries the form has no input for; the match points box shows one
// month's points and replaces a month-by-month plan once edited.
static void checkDevelopmentPlans(HWND window, WindowState *state, const wchar_t *directory) {
	wchar_t path[HARNESS_PATH_LENGTH];
	(void)swprintf(path, HARNESS_PATH_LENGTH, L"%lsfm24-development-plans.json", directory);
	static const char planned[] =
		"{\"format\": \"fm24-development/1\", \"fields\": [{\"name\": \"person_uid\", \"u32\": 2000147523},\n"
		"{\"name\": \"match_points.month1\", \"u16\": 90}, {\"name\": \"match_points.month2\", \"u16\": 30},\n"
		"{\"name\": \"training_focus.month1\", \"u8\": 255}, {\"name\": \"injury.window1.start\", \"u16\": 30},\n"
		"{\"name\": \"injury.window1.days\", \"u16\": 42}]}";
	static const char others[] = ",\n    {\"name\": \"training_focus.month1\", \"u8\": 255},\n"
															 "    {\"name\": \"injury.window1.start\", \"u16\": 30},\n"
															 "    {\"name\": \"injury.window1.days\", \"u16\": 42}";
	ASSERT_BOOL_EQ(files_write(path, planned, sizeof planned - 1), true);
	ASSERT_BOOL_EQ(openDevelopment(window, state, path), true);
	wchar_t text[16] = L"x";
	GetWindowTextW(state->develop[DEVELOP_POINTS], text, 16);
	ASSERT_INT_EQ(wcscmp(text, L""), 0);
	ASSERT_BOOL_EQ(saveDevelopment(window, state, path), true);
	ASSERT_BOOL_EQ(
		fileHas(path, ",\n    {\"name\": \"match_points.month1\", \"u16\": 90},\n"
									"    {\"name\": \"match_points.month2\", \"u16\": 30}") &&
			fileHas(path, others),
		true
	);

	// Typing replaces the plan with one value, which reopens in the box.
	typePoints(window, state, L"45");
	ASSERT_BOOL_EQ(state->trainingDirty, true);
	ASSERT_BOOL_EQ(saveDevelopment(window, state, path), true);
	ASSERT_BOOL_EQ(fileHas(path, "{\"name\": \"match_points.month1\", \"u16\": 45}"), true);
	ASSERT_BOOL_EQ(fileHas(path, "match_points.month2") || !fileHas(path, others), false);
	typePoints(window, state, L"");
	ASSERT_BOOL_EQ(openDevelopment(window, state, path), true);
	GetWindowTextW(state->develop[DEVELOP_POINTS], text, 16);
	ASSERT_INT_EQ(wcscmp(text, L"45"), 0);

	// Out of range is refused on the Simulation tab; a cleared box plans nothing.
	typePoints(window, state, L"70000");
	int errors = errorMessages;
	ASSERT_BOOL_EQ(saveDevelopment(window, state, path), false);
	ASSERT_INT_EQ(errorMessages, errors + 1);
	ASSERT_INT_EQ(wcscmp(lastError, L"Cannot save: Match points per month must be a number from 0 to 65535."), 0);
	ASSERT_INT_EQ(TabCtrl_GetCurSel(state->trainingTabs), 1);
	typePoints(window, state, L"");
	ASSERT_BOOL_EQ(saveDevelopment(window, state, path), true);
	ASSERT_BOOL_EQ(fileHas(path, "\"match_points.month1\"") || !fileHas(path, others), false);

	static const char bad[] =
		"{\"format\": \"fm24-development/1\", \"fields\": [{\"name\": \"person_uid\", \"u32\": 2000147523}, "
		"{\"name\": \"matches.month1.count\", \"hex\": \"0400\"}]}";
	ASSERT_BOOL_EQ(files_write(path, bad, sizeof bad - 1), true);
	ASSERT_BOOL_EQ(openDevelopment(window, state, path), false);
	ASSERT_INT_EQ(wcscmp(lastError, L"Cannot open the development file: matches.month1.count has the wrong kind of value"), 0);
	TabCtrl_SetCurSel(state->trainingTabs, 0);
	selectTab(state);
	ASSERT_BOOL_EQ(DeleteFileW(path), true);
}

// Opens the repository's kellyman.json, saves it as get-development writes it less what only the
// game knows, and refuses to save empty or out-of-range values.
static void checkDevelopmentFiles(HWND window, WindowState *state) {
	char source[HARNESS_PATH_LENGTH];
	(void)snprintf(source, sizeof source, "%s", __FILE__);
	for (unsigned up = 0; up < 2; ++up) {
		char *slash = strrchr(source, '/');
		char *back = strrchr(source, '\\');
		slash = back > slash ? back : slash;
		ASSERT_BOOL_EQ(slash != NULL, true);
		if (!slash) {
			return;
		}
		*slash = 0;
	}
	(void)snprintf(source + strlen(source), sizeof source - strlen(source), "/kellyman.json");
	wchar_t sample[HARNESS_PATH_LENGTH];
	ASSERT_BOOL_EQ(widen(source, sample, HARNESS_PATH_LENGTH), true);
	ASSERT_BOOL_EQ(openDevelopment(window, state, sample), true);
	checkInput(state, "person_uid", L"2000147523");
	checkInput(state, "current_ability", L"99");
	checkInput(state, "ratings.pos_amc", L"20");
	checkInput(state, "ratings.left_foot", L"100");
	checkInput(state, "coach_workload.tackling", L"11");
	checkInput(state, "fatigue", L"-58");
	checkInput(state, "training_progress.gk_handling", L"-100");
	checkInput(state, "ability_carry", L"00000000");
	checkInput(state, "schedule.week1.day6.slot2", L"Team Match/Match Practice");
	checkInput(state, "schedule.week1.day3.slot3", L"Extra Curricular Team Bonding");
	checkInput(state, "training_focus", L""); // the export has no focus record
	checkInput(state, "training_intensity", L"Team workload");
	ASSERT_BOOL_EQ(!state->trainingDirty && wcscmp(state->trainingPath, sample) == 0, true);
	firstLine(state->trainingSummary, L"Viewing development: kellyman.json");
	checkFormat(state->trainingSummary, 21, 34, CFE_BOLD, GetSysColor(COLOR_WINDOWTEXT));

	wchar_t temporary[HARNESS_PATH_LENGTH];
	wchar_t saved[HARNESS_PATH_LENGTH];
	wchar_t refused[HARNESS_PATH_LENGTH];
	DWORD length = GetTempPathW(HARNESS_PATH_LENGTH, temporary);
	ASSERT_BOOL_EQ(length > 0 && length < HARNESS_PATH_LENGTH - 40, true);
	(void)swprintf(saved, HARNESS_PATH_LENGTH, L"%lsfm24-development-saved.json", temporary);
	(void)swprintf(refused, HARNESS_PATH_LENGTH, L"%lsfm24-development-refused.json", temporary);
	(void)DeleteFileW(refused);
	ASSERT_BOOL_EQ(saveDevelopment(window, state, saved), true);
	ASSERT_BOOL_EQ(!state->trainingDirty && wcscmp(state->trainingPath, saved) == 0, true);
	firstLine(state->trainingSummary, L"Viewing development: fm24-development-saved.json");
	ByteBuffer expected = {0};
	ByteBuffer written = {0};
	ASSERT_BOOL_EQ(files_read(sample, &expected) && files_read(saved, &written), true);
	char *text = malloc(expected.length + 1);
	ASSERT_BOOL_EQ(text != NULL, true);
	if (text) {
		memcpy(text, buffer_string(&expected), expected.length + 1);
		// A checkout with core.autocrlf turns the sample's line feeds into CRLFs; the writer emits LFs.
		char *end = text;
		for (const char *in = text; (*end = *in) != '\0'; ++in) {
			end += *in != '\r';
		}
		ASSERT_BOOL_EQ(cutText(text, "  // Exported on day 186 of 2023 (game date).\n"), true);
		ASSERT_BOOL_EQ(cutText(text, "  \"source\": \"Omari Kellyman\",\n"), true);
		ASSERT_BOOL_EQ(cutText(text, "; develops on day 11 of each month"), true);
		ASSERT_BOOL_EQ(cutText(text, "\"player\": \"Omari Kellyman\", "), true);
		ASSERT_INT_EQ(strcmp(buffer_string(&written), text), 0);
		free(text);
	}
	buffer_free(&expected);
	buffer_free(&written);

	checkRefused(window, state, "ratings.pos_gk", L"21", L"Cannot save: Positions: GK must be a number from 1 to 20.", refused);
	checkRefused(window, state, "person_uid", L"", L"Cannot save: Person UID is empty.", refused);
	checkRefused(window, state, "coach_workload.attacking", L"", L"Cannot save: Workload (Attacking) is empty; fill all of coach_workload or none of it.", refused);
	checkRefused(window, state, "coach_workload.attacking", L"101", L"Cannot save: Workload (Attacking) must be a number from 0 to 100.", refused);
	checkRefused(window, state, "fatigue", L"-4x", L"Cannot save: Fatigue must be a number from -32768 to 32767.", refused);
	checkRefused(window, state, "ability_carry", L"0000", L"Cannot save: Ability carry (hex) must be 8 hex digits.", refused);
	checkInput(state, "ratings.pos_gk", L"1");

	// Edits are kept until discarded, and a file that does not fit leaves the form as it was.
	ASSERT_BOOL_EQ(state->trainingDirty, true);
	unsigned prompts = discardPrompts;
	discardAnswer = IDNO;
	ASSERT_BOOL_EQ(closeBlocked(window, state), true);
	ASSERT_INT_EQ(discardPrompts, prompts + 1);
	static const char bad[] =
		"{\"format\": \"fm24-development/1\", \"fields\": [{\"name\": \"current_ability\", \"u16\": 5}, "
		"{\"name\": \"ratings\", \"u8\": 3}]}";
	ASSERT_BOOL_EQ(files_write(refused, bad, sizeof bad - 1), true);
	int errors = errorMessages;
	ASSERT_BOOL_EQ(openDevelopment(window, state, refused), false);
	ASSERT_INT_EQ(errorMessages, errors + 1);
	ASSERT_INT_EQ(wcscmp(lastError, L"Cannot open the development file: ratings has the wrong kind of value"), 0);
	checkInput(state, "current_ability", L"99");
	ASSERT_BOOL_EQ(DeleteFileW(refused), true);
	checkDevelopmentExport(window, state, temporary);
	checkBlankDevelopment(window, state, refused);
	checkDevelopmentPlans(window, state, temporary);
	ASSERT_BOOL_EQ(openDevelopment(window, state, saved), true);
	ASSERT_BOOL_EQ(!state->trainingDirty && closeBlocked(window, state) == false, true);
	checkTrainingSimulation(window, state, saved);
	checkTrainingSearch(window, state, saved);
	ASSERT_BOOL_EQ(DeleteFileW(saved), true);
}

static void checkTrainingControls(const WindowState *state) {
	ASSERT_BOOL_EQ(GetWindowLongW(state->trainingContent, GWL_STYLE) & WS_CLIPCHILDREN, false);
	for (unsigned i = 0; i < TRAINING_FIELD_COUNT; ++i) {
		wchar_t text[128] = {0};
		GetWindowTextW(state->trainingLabels[i], text, 128);
		ASSERT_INT_EQ(wcscmp(text, trainingFields[i].label), 0);
		const TrainingChoices *choices = state->trainingTargets[i].choices;
		if (choices && !choices->blank) { // starts on its first item
			GetWindowTextW(state->trainingInputs[i], text, 128);
			ASSERT_INT_EQ(wcscmp(text, choices->items[0].name), 0);
		} else {
			ASSERT_INT_EQ(GetWindowTextLengthW(state->trainingInputs[i]), 0);
		}
		ASSERT_BOOL_EQ(GetWindowLongW(state->trainingInputs[i], GWL_STYLE) & WS_TABSTOP, true);
		ASSERT_BOOL_EQ(IsWindowEnabled(state->trainingInputs[i]), true);
		ASSERT_BOOL_EQ(GetParent(state->trainingInputs[i]) == state->trainingContent, true);
		if (!trainingCombo(&state->trainingTargets[i])) {
			wchar_t widest[24];
			trainingWidest(&state->trainingTargets[i], widest, 24);
			ASSERT_BOOL_EQ(
				SendMessageW(state->trainingInputs[i], EM_GETLIMITTEXT, 0, 0) == (LRESULT)wcslen(widest),
				true
			);
		} else if (choices) {
			ASSERT_INT_EQ(
				(int)SendMessageW(state->trainingInputs[i], CB_GETCOUNT, 0, 0),
				(int)choices->count + choices->blank
			);
		} else {
			ASSERT_BOOL_EQ(SendMessageW(state->trainingInputs[i], CB_GETCOUNT, 0, 0) > 40, true);
		}
	}
	ASSERT_BOOL_EQ(
		SendMessageW(state->trainingInputs[trainingIndex("ratings.pace")], EM_GETLIMITTEXT, 0, 0) == 3,
		true
	);
	ASSERT_BOOL_EQ(
		SendMessageW(state->trainingInputs[trainingIndex("fatigue")], EM_GETLIMITTEXT, 0, 0) == 6, true
	);
	ASSERT_BOOL_EQ(
		SendMessageW(state->trainingInputs[trainingIndex("person_uid")], EM_GETLIMITTEXT, 0, 0) == 10,
		true
	);
	ASSERT_BOOL_EQ(
		SendMessageW(state->trainingInputs[trainingIndex("ratings.pos_gk")], EM_GETLIMITTEXT, 0, 0) == 2,
		true
	);
	checkTrainingTargets(state);
}

// Column headings are bold and underlined; condition ... training happiness share one row at the
// bottom of the Player group.
static void checkTrainingHeadings(const WindowState *state) {
	LOGFONTW font = {0};
	ASSERT_INT_EQ(GetObjectW(state->columnHeadingFont, sizeof font, &font), sizeof font);
	ASSERT_BOOL_EQ(font.lfWeight == FW_BOLD && font.lfUnderline, true);
	for (unsigned i = 0; i < TRAINING_SECTION_COUNT; ++i) {
		for (unsigned column = 0; column < TRAINING_COLUMN_LIMIT; ++column) {
			HWND heading = state->trainingHeadings[i][column];
			ASSERT_BOOL_EQ(heading != NULL, trainingSections[i].headings[column] != NULL);
			ASSERT_BOOL_EQ(
				!heading ||
					(HFONT)SendMessageW(heading, WM_GETFONT, 0, 0) == state->columnHeadingFont,
				true
			);
		}
	}
	HWND content = state->trainingContent;
	RECT player = controlBounds(content, state->trainingGroups[TRAINING_PLAYER]);
	RECT ratings = controlBounds(content, state->trainingInputs[trainingIndex("ratings.work_rate")]);
	static const char *const row[] = {
		"condition", "fatigue", "sharpness", "morale", "training_happiness"};
	RECT previous = {0};
	for (unsigned i = 0; i < sizeof row / sizeof row[0]; ++i) {
		unsigned index = trainingIndex(row[i]);
		ASSERT_INT_EQ(trainingFields[index].section, SECTION_CONDITION);
		RECT label = controlBounds(content, state->trainingLabels[index]);
		RECT input = controlBounds(content, state->trainingInputs[index]);
		ASSERT_BOOL_EQ(label.top > ratings.bottom && input.bottom < player.bottom, true);
		ASSERT_BOOL_EQ(i == 0 || (label.top == previous.top && label.left > previous.right), true);
		previous = input;
	}
	// Match experience sits under Condition, in its column.
	unsigned experience = trainingIndex("development_period.total");
	ASSERT_INT_EQ(trainingFields[experience].section, SECTION_CONDITION);
	RECT condition = controlBounds(content, state->trainingLabels[trainingIndex("condition")]);
	RECT label = controlBounds(content, state->trainingLabels[experience]);
	RECT input = controlBounds(content, state->trainingInputs[experience]);
	ASSERT_BOOL_EQ(label.left == condition.left && label.top > condition.bottom, true);
	ASSERT_BOOL_EQ(input.bottom < player.bottom, true);
}

// Each input shares its label's row, inside its group, and is as wide as its legal values need.
static void checkTrainingLayout(const WindowState *state) {
	HWND content = state->trainingContent;
	RECT page;
	GetClientRect(state->trainingPage, &page);
	// The page only scrolls down, so the form must fit its width.
	ASSERT_BOOL_EQ(controlBounds(state->trainingPage, content).right <= page.right, true);
	for (unsigned i = 0; i < TRAINING_FIELD_COUNT; ++i) {
		RECT label = controlBounds(content, state->trainingLabels[i]);
		RECT input = controlBounds(content, state->trainingInputs[i]);
		RECT group = controlBounds(content, state->trainingGroups[trainingSections[trainingFields[i].section].group]);
		ASSERT_BOOL_EQ(label.top == input.top && label.right <= input.left, true);
		ASSERT_BOOL_EQ(contains(group, input) && label.left > group.left, true);
		ASSERT_BOOL_EQ(input.right < page.right, true);
		ASSERT_INT_EQ(input.bottom - input.top, scaled(state, 28));
		ASSERT_BOOL_EQ(
			(HFONT)SendMessageW(state->trainingLabels[i], WM_GETFONT, 0, 0) == state->font, true
		);
		ASSERT_BOOL_EQ(
			(HFONT)SendMessageW(state->trainingInputs[i], WM_GETFONT, 0, 0) == state->font, true
		);
	}
	for (unsigned group = 1; group < TRAINING_GROUP_COUNT; ++group) {
		RECT above = controlBounds(content, state->trainingGroups[group - 1]);
		RECT below = controlBounds(content, state->trainingGroups[group]);
		ASSERT_BOOL_EQ(above.bottom < below.top, true);
	}
	// The ratings table: five columns left to right, sharing rows.
	static const char *const firsts[] = {
		"ratings.pos_gk", "ratings.aerial_reach", "ratings.corners", "ratings.aggression", "ratings.acceleration"};
	for (unsigned column = 1; column < TRAINING_COLUMN_LIMIT; ++column) {
		RECT left = controlBounds(content, state->trainingInputs[trainingIndex(firsts[column - 1])]);
		RECT right = controlBounds(content, state->trainingLabels[trainingIndex(firsts[column])]);
		RECT heading = controlBounds(content, state->trainingHeadings[SECTION_RATINGS][column]);
		ASSERT_BOOL_EQ(left.right < right.left && left.top == right.top, true);
		ASSERT_BOOL_EQ(heading.left == right.left && heading.bottom <= right.top, true);
	}
	int small = controlWidth(content, state->trainingInputs[trainingIndex("training_facilities")]);
	int medium = controlWidth(content, state->trainingInputs[trainingIndex("condition")]);
	int large = controlWidth(content, state->trainingInputs[trainingIndex("fatigue")]);
	int session = controlWidth(content, state->trainingInputs[trainingIndex("schedule.week1.day1.slot1")]);
	ASSERT_BOOL_EQ(small < medium && medium < large && large < session, true);
	ASSERT_INT_EQ(controlWidth(content, state->trainingInputs[trainingIndex("ratings.pos_st")]), small);
	// "Use in-game schedule?" sits inside the Schedule group, above the slots' headings.
	RECT inGame = controlBounds(content, state->trainingInGame);
	RECT heading = controlBounds(content, state->trainingHeadings[SECTION_SCHEDULE][0]);
	ASSERT_BOOL_EQ(contains(controlBounds(content, state->trainingGroups[TRAINING_SCHEDULE]), inGame), true);
	ASSERT_BOOL_EQ(inGame.bottom <= heading.top, true);
	// "Set all to Rest" sits between the slots and the preview.
	RECT rest = controlBounds(content, state->trainingRest);
	RECT lastSlot = controlBounds(content, state->trainingInputs[trainingIndex("schedule.week1.day7.slot3")]);
	ASSERT_BOOL_EQ(lastSlot.bottom < rest.top, true);
	ASSERT_BOOL_EQ(rest.bottom < controlBounds(content, state->preview[PREVIEW_BUTTON]).top, true);
	checkTrainingHeadings(state);
}

// The Training tab's Player tab holds the player search and form; its Simulation tab is empty.
static void checkTrainingTabs(HWND window, WindowState *state) {
	ASSERT_INT_EQ(TabCtrl_GetItemCount(state->trainingTabs), 2);
	ASSERT_INT_EQ(TabCtrl_GetCurSel(state->trainingTabs), 0);
	wchar_t text[32] = {0};
	TCITEMW tab = {.mask = TCIF_TEXT, .pszText = text, .cchTextMax = 32};
	ASSERT_BOOL_EQ(SendMessageW(state->trainingTabs, TCM_GETITEMW, 0, (LPARAM)&tab), true);
	ASSERT_INT_EQ(wcscmp(text, L"Player"), 0);
	ASSERT_BOOL_EQ(SendMessageW(state->trainingTabs, TCM_GETITEMW, 1, (LPARAM)&tab), true);
	ASSERT_INT_EQ(wcscmp(text, L"Simulation"), 0);
	ASSERT_BOOL_EQ(
		(HFONT)SendMessageW(state->trainingTabs, WM_GETFONT, 0, 0) == state->font, true
	);
	NMHDR notification = {.hwndFrom = state->trainingTabs, .code = (UINT)TCN_SELCHANGE};
	TabCtrl_SetCurSel(state->trainingTabs, 1);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&notification) == 0, true);
	ASSERT_BOOL_EQ(controlVisible(state->trainingTabs) && controlVisible(state->trainingSummary), true);
	ASSERT_BOOL_EQ(controlVisible(state->trainingPicker) || controlVisible(state->trainingPage), false);
	MSG key = {.hwnd = state->trainingTabs, .message = WM_KEYDOWN, .wParam = VK_NEXT};
	ASSERT_BOOL_EQ(handleKey(window, state, &key), false);
	changeMainTab(window, state, 0);
	ASSERT_BOOL_EQ(controlVisible(state->trainingTabs), false);
	TabCtrl_SetCurSel(state->mainTabs, 1);
	TabCtrl_SetCurSel(state->trainingTabs, 0);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&notification) == 0, true);
	checkTrainingVisible(window, state);
}

static void checkTrainingForm(HWND window, WindowState *state) {
	checkTrainingFields();
	ASSERT_BOOL_EQ(controlVisible(state->trainingPage), false);
	checkTrainingControls(state);
	firstLine(state->trainingSummary, L"This development object is not saved. Click here to export it.");
	changeMainTab(window, state, 1);
	HWND open = state->trainingFileButtons[FILE_OPEN_BUTTON];
	HWND save = state->trainingFileButtons[FILE_SAVE_BUTTON];
	ASSERT_BOOL_EQ(GetNextDlgTabItem(window, state->mainTabs, FALSE) == state->trainingSummary, true);
	ASSERT_BOOL_EQ(GetNextDlgTabItem(window, state->trainingSummary, FALSE) == open, true);
	ASSERT_BOOL_EQ(GetNextDlgTabItem(window, open, FALSE) == save, true);
	ASSERT_BOOL_EQ(GetNextDlgTabItem(window, save, FALSE) == state->trainingTabs, true);
	ASSERT_BOOL_EQ(
		GetNextDlgTabItem(window, state->trainingTabs, FALSE) == state->trainingPicker, true
	);
	ASSERT_BOOL_EQ(
		GetNextDlgTabItem(window, state->trainingPicker, FALSE) == state->trainingInputs[0], true
	);
	checkTrainingTabs(window, state);
	// An empty form keeps the club's schedule: ticked, the slots hidden; cleared, they show.
	ASSERT_BOOL_EQ(inGameSchedule(state) && !slotsVisible(state), true);
	clickInGame(state);
	ASSERT_BOOL_EQ(!inGameSchedule(state) && slotsVisible(state) && state->trainingDirty, true);
	checkRestButton(state);
	unsigned firstSlot = trainingIndex("schedule.week1.day1.slot1");
	for (unsigned i = 1; i < TRAINING_FIELD_COUNT; ++i) {
		HWND previous = i == firstSlot ? state->trainingInGame : state->trainingInputs[i - 1];
		ASSERT_BOOL_EQ(GetNextDlgTabItem(window, previous, FALSE) == state->trainingInputs[i], true);
	}
	ASSERT_BOOL_EQ(
		GetNextDlgTabItem(window, state->trainingInputs[firstSlot - 1], FALSE) == state->trainingInGame,
		true
	);
	static const char *const names[] = {"fatigue", "ability_carry", "schedule.week1.day7.slot3"};
	static const wchar_t *const values[] = {L"-58", L"ABCDEF01", L"Team Rest"};
	ASSERT_BOOL_EQ(SetWindowTextW(state->trainingInputs[trainingIndex(names[0])], values[0]), true);
	ASSERT_BOOL_EQ(SetWindowTextW(state->trainingInputs[trainingIndex(names[1])], values[1]), true);
	HWND rest = state->trainingInputs[trainingIndex(names[2])];
	ASSERT_BOOL_EQ(SendMessageW(rest, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)values[2]) >= 0, true);
	static const UINT resolutions[] = {96, 144};
	for (unsigned resolution = 0; resolution < 2; ++resolution) {
		state->dpi = resolutions[resolution];
		ASSERT_BOOL_EQ(setFonts(state) && setMetadata(state), true);
		minimumSize(window);
		layout(window, state);
		checkTrainingLayout(state);
		RECT form = controlBounds(window, state->trainingPage);
		RECT openBounds = controlBounds(window, open);
		RECT saveBounds = controlBounds(window, save);
		RECT tabs = controlBounds(window, state->trainingTabs);
		RECT summary = controlBounds(window, state->trainingSummary);
		ASSERT_BOOL_EQ(openBounds.right < saveBounds.left && saveBounds.bottom < tabs.top, true);
		ASSERT_BOOL_EQ(summary.right < openBounds.left && summary.bottom < tabs.top, true);
		ASSERT_BOOL_EQ(openBounds.top == summary.top && tabs.top < form.top, true);
		ASSERT_INT_EQ(saveBounds.right, tabs.right - scaled(state, 12));
		RECT page;
		GetClientRect(state->trainingPage, &page);
		SendMessageW(state->trainingPage, WM_VSCROLL, SB_BOTTOM, 0);
		ASSERT_BOOL_EQ(GetScrollPos(state->trainingPage, SB_VERT) > 0, true);
		RECT last = controlBounds(state->trainingPage, state->trainingInputs[TRAINING_FIELD_COUNT - 1]);
		ASSERT_BOOL_EQ(last.top >= 0 && last.bottom <= page.bottom, true);
		SendMessageW(
			state->trainingContent,
			WM_COMMAND,
			MAKEWPARAM(0, EN_SETFOCUS),
			(LPARAM)state->trainingInputs[0]
		);
		ASSERT_INT_EQ(GetScrollPos(state->trainingPage, SB_VERT), 0);
		state->trainingWheel = 0;
		for (unsigned i = 0; i < 2; ++i) {
			ASSERT_BOOL_EQ(
				windowProcedure(window, WM_MOUSEWHEEL, MAKEWPARAM(0, (WORD)(-WHEEL_DELTA / 2)), 0) == 0,
				true
			);
			ASSERT_INT_EQ(GetScrollPos(state->trainingPage, SB_VERT), i == 0 ? 0 : scaled(state, 96));
		}
		// The wheel over a closed session drop-down scrolls the form and keeps the session.
		LRESULT selected = SendMessageW(rest, CB_GETCURSEL, 0, 0);
		MSG wheel = {.hwnd = rest, .message = WM_MOUSEWHEEL, .wParam = MAKEWPARAM(0, (WORD)-WHEEL_DELTA)};
		ASSERT_BOOL_EQ(handleKey(window, state, &wheel), true);
		ASSERT_INT_EQ(GetScrollPos(state->trainingPage, SB_VERT), scaled(state, 192));
		ASSERT_BOOL_EQ(SendMessageW(rest, CB_GETCURSEL, 0, 0) == selected, true);
		wheel.wParam = MAKEWPARAM(0, WHEEL_DELTA);
		ASSERT_BOOL_EQ(handleKey(window, state, &wheel), true);
		ASSERT_INT_EQ(GetScrollPos(state->trainingPage, SB_VERT), scaled(state, 96));
		MSG key = {.hwnd = state->trainingInputs[0], .message = WM_KEYDOWN, .wParam = VK_NEXT};
		ASSERT_BOOL_EQ(handleKey(window, state, &key), true);
		ASSERT_BOOL_EQ(GetScrollPos(state->trainingPage, SB_VERT) > scaled(state, 96), true);
		key.wParam = VK_PRIOR;
		ASSERT_BOOL_EQ(handleKey(window, state, &key), true);
		ASSERT_INT_EQ(GetScrollPos(state->trainingPage, SB_VERT), scaled(state, 96));
		changeMainTab(window, state, 0);
		changeMainTab(window, state, 1);
		ASSERT_INT_EQ(GetScrollPos(state->trainingPage, SB_VERT), scaled(state, 96));
	}
	for (unsigned j = 0; j < sizeof names / sizeof names[0]; ++j) {
		wchar_t text[32] = {0};
		ASSERT_BOOL_EQ(GetWindowTextW(state->trainingInputs[trainingIndex(names[j])], text, 32) > 0, true);
		ASSERT_INT_EQ(wcscmp(text, values[j]), 0);
	}
	ASSERT_BOOL_EQ(state->venueDirty || fixtureData_hasPlayerEdits(&state->playerEdits), false);
	ASSERT_BOOL_EQ(state->simulationThread || state->fileThread || state->replacementThread, false);
	ASSERT_BOOL_EQ(state->trainingDirty, true);
	checkDevelopmentFiles(window, state);
	state->dpi = 96;
	ASSERT_BOOL_EQ(setFonts(state) && setMetadata(state), true);
	ASSERT_BOOL_EQ(SetWindowPos(window, NULL, 0, 0, 900, 600, SWP_NOMOVE | SWP_NOZORDER), true);
	layout(window, state);
	changeMainTab(window, state, 0);
}

static void checkControlColors(HWND window, HWND control, UINT message) {
	HDC dc = GetDC(control);
	ASSERT_BOOL_EQ(dc != NULL, true);
	ASSERT_BOOL_EQ(
		windowProcedure(window, message, (WPARAM)dc, (LPARAM)control) ==
			(LRESULT)GetSysColorBrush(COLOR_WINDOW),
		true
	);
	ASSERT_BOOL_EQ(GetBkMode(dc) == TRANSPARENT, true);
	ASSERT_BOOL_EQ(GetTextColor(dc) == GetSysColor(COLOR_WINDOWTEXT), true);
	ASSERT_BOOL_EQ(GetBkColor(dc) == GetSysColor(COLOR_WINDOW), true);
	ASSERT_BOOL_EQ(ReleaseDC(control, dc), true);
}

static void clickTeam(HWND window, WindowState *state, unsigned side, unsigned control) {
	ASSERT_BOOL_EQ(
		windowProcedure(
			window, WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), (LPARAM)state->teamControls[side][control]
		) == 0,
		true
	);
}

static void checkTeamLayout(HWND window, WindowState *state, unsigned side) {
	RECT heading = controlBounds(window, state->headings[side]);
	RECT icon = controlBounds(window, state->teamControls[side][TEAM_ICON]);
	HDC dc = GetDC(window);
	ASSERT_BOOL_EQ(dc != NULL, true);
	if (dc) {
		HGDIOBJ old = SelectObject(dc, state->headingFont);
		TEXTMETRICW metrics = {0};
		ASSERT_BOOL_EQ(GetTextMetricsW(dc, &metrics), true);
		int offset = icon.top + icon.bottom - 2 * heading.top - metrics.tmHeight;
		ASSERT_BOOL_EQ(offset >= -1 && offset <= 1, true);
		SelectObject(dc, old);
		ASSERT_BOOL_EQ(ReleaseDC(window, dc), true);
	}
	ASSERT_BOOL_EQ(icon.left == heading.right, true);
	ASSERT_INT_EQ(icon.bottom - icon.top, scaled(state, 27));
	if (!state->editingTeam[side]) {
		return;
	}
	RECT input = controlBounds(window, state->teamControls[side][TEAM_INPUT]);
	RECT confirm = controlBounds(window, state->teamControls[side][TEAM_CONFIRM]);
	RECT cancel = controlBounds(window, state->teamControls[side][TEAM_CANCEL]);
	RECT error = controlBounds(window, state->teamControls[side][TEAM_ERROR]);
	RECT tabs = controlBounds(window, state->tabs);
	ASSERT_BOOL_EQ(input.left == heading.right && input.top == heading.top, true);
	ASSERT_BOOL_EQ(confirm.left > input.right && cancel.left > confirm.right, true);
	RECT actions = controlBounds(window, state->playerButtons[side][0]);
	ASSERT_BOOL_EQ(error.left > cancel.right && error.right < tabs.right, true);
	ASSERT_BOOL_EQ(error.right < actions.left, true);
	ASSERT_BOOL_EQ(error.top < cancel.bottom, true);
}

static void
checkTeamHeading(HWND window, WindowState *state, unsigned side, const wchar_t *expected) {
	HDC dc = GetDC(window);
	ASSERT_BOOL_EQ(dc != NULL, true);
	HGDIOBJ old = SelectObject(dc, state->headingFont);
	SIZE extent = {0};
	ASSERT_BOOL_EQ(GetTextExtentPoint32W(dc, expected, (int)wcslen(expected), &extent), true);
	SelectObject(dc, old);
	ASSERT_BOOL_EQ(ReleaseDC(window, dc), true);
	RECT heading = controlBounds(window, state->headings[side]);
	RECT pitch = controlBounds(window, state->pitches[side]);
	int width = extent.cx + scaled(state, 4);
	// The edit icon follows the heading, then a gap before the first player button.
	RECT actions = controlBounds(window, state->playerButtons[side][0]);
	int maximum = actions.left - pitch.left - scaled(state, 27) - scaled(state, 6);
	ASSERT_INT_EQ(heading.right - heading.left, width < maximum ? width : maximum);
	if (width <= maximum) {
		wchar_t text[2 * FIXTURE_TEXT + 128] = {0};
		ASSERT_BOOL_EQ(GetWindowTextW(state->headings[side], text, 2 * FIXTURE_TEXT + 128) > 0, true);
		ASSERT_INT_EQ(wcscmp(text, expected), 0);
	}
	checkTeamLayout(window, state, side);
}

static void checkHeadingResize(HWND window, WindowState *state, unsigned side) {
	char tactic[FIXTURE_TEXT];
	strcpy(tactic, state->data->teams[side].tactic);
	memset(state->data->teams[side].tactic, 'W', 120);
	state->data->teams[side].tactic[120] = 0;
	ASSERT_BOOL_EQ(setHeadings(state), true);
	wchar_t expected[2 * FIXTURE_TEXT + 128];
	wchar_t wideTactic[FIXTURE_TEXT];
	wchar_t wideTeam[FIXTURE_TEXT];
	wchar_t wideFormation[FIXTURE_TEXT];
	ASSERT_BOOL_EQ(widen(state->data->teams[side].tactic, wideTactic, FIXTURE_TEXT), true);
	ASSERT_BOOL_EQ(widen(state->data->teams[side].name, wideTeam, FIXTURE_TEXT), true);
	ASSERT_BOOL_EQ(
		widen(
			state->data->teams[side].formation[0] ? state->data->teams[side].formation
																						: "Formation unknown",
			wideFormation,
			FIXTURE_TEXT
		),
		true
	);
	ASSERT_BOOL_EQ(
		swprintf(
			expected,
			2 * FIXTURE_TEXT + 128,
			L"%ls: %ls - %ls [%ls]",
			side ? L"Away" : L"Home",
			wideTeam,
			wideTactic,
			wideFormation
		) > 0,
		true
	);
	static const UINT resolutions[] = {96, 144};
	for (unsigned i = 0; i < sizeof resolutions / sizeof resolutions[0]; ++i) {
		state->dpi = resolutions[i];
		ASSERT_BOOL_EQ(setFonts(state), true);
		ASSERT_BOOL_EQ(SetWindowPos(window, NULL, 0, 0, 900, 900, SWP_NOMOVE | SWP_NOZORDER), true);
		layout(window, state);
		checkTeamHeading(window, state, side, expected);
		// Simulate text altered by the ellipsis control before expanding it.
		ASSERT_BOOL_EQ(SetWindowTextW(state->headings[side], L"Away..."), true);
		ASSERT_BOOL_EQ(SetWindowPos(window, NULL, 0, 0, 4000, 900, SWP_NOMOVE | SWP_NOZORDER), true);
		layout(window, state);
		checkTeamHeading(window, state, side, expected);
	}
	strcpy(state->data->teams[side].tactic, tactic);
	state->dpi = 96;
	ASSERT_BOOL_EQ(setFonts(state), true);
	ASSERT_BOOL_EQ(setHeadings(state), true);
	ASSERT_BOOL_EQ(SetWindowPos(window, NULL, 0, 0, 900, 600, SWP_NOMOVE | SWP_NOZORDER), true);
	layout(window, state);
}

static void checkTeamIcon(HWND window, WindowState *state, unsigned teamSide) {
	HDC dc = GetDC(window);
	ASSERT_BOOL_EQ(dc != NULL, true);
	if (!dc) {
		return;
	}
	HDC memory = CreateCompatibleDC(dc);
	HBITMAP bitmap = CreateCompatibleBitmap(dc, 54, 54);
	ASSERT_BOOL_EQ(memory && bitmap, true);
	if (!memory || !bitmap) {
		if (memory) {
			DeleteDC(memory);
		}
		if (bitmap) {
			DeleteObject(bitmap);
		}
		ReleaseDC(window, dc);
		return;
	}
	HGDIOBJ old = SelectObject(memory, bitmap);
	ASSERT_BOOL_EQ(old != NULL, true);
	UINT originalDpi = state->dpi;
	static const UINT resolutions[] = {96, 120, 144, 192};
	for (unsigned i = 0; old && i < sizeof resolutions / sizeof resolutions[0]; ++i) {
		state->dpi = resolutions[i];
		int side = scaled(state, 27);
		DRAWITEMSTRUCT draw = {.hwndItem = state->teamControls[teamSide][TEAM_ICON],
			.hDC = memory,
			.rcItem = {0, 0, side, side}};
		ASSERT_BOOL_EQ(windowProcedure(window, WM_DRAWITEM, 0, (LPARAM)&draw) == TRUE, true);
		COLORREF normal[54 * 54];
		unsigned blue = 0;
		unsigned blended = 0;
		COLORREF background = GetSysColor(COLOR_WINDOW);
		for (int y = 0; y < side; ++y) {
			for (int x = 0; x < side; ++x) {
				COLORREF pixel = GetPixel(memory, x, y);
				normal[y * side + x] = pixel;
				blue += pixel == RGB_BLUE;
				blended += pixel != RGB_BLUE && pixel != background && pixel != CLR_INVALID;
			}
		}
		// Small sizes are mostly anti-aliased edges, so scale the coverage check with the icon.
		ASSERT_BOOL_EQ(blue > 0 && blended > 0 && blue + blended > (unsigned)(side * side / 10), true);
		ASSERT_BOOL_EQ(GetPixel(memory, 0, 0) == background, true);
		ASSERT_INT_EQ(state->editIconSize, side - 2 * scaled(state, 3));
		ASSERT_BOOL_EQ(state->editIconColor == RGB_BLUE, true);
		ASSERT_BOOL_EQ(state->editIconBackground == background, true);
		BITMAP image = {0};
		ASSERT_INT_EQ(GetObjectW(state->editIcon, sizeof image, &image), sizeof image);
		ASSERT_BOOL_EQ(
			image.bmWidth == state->editIconSize && image.bmHeight == state->editIconSize, true
		);
		HBITMAP cached = state->editIcon;
		ASSERT_BOOL_EQ(drawEditIcon(state, &draw), true);
		ASSERT_BOOL_EQ(state->editIcon == cached, true);

		draw.itemState = ODS_SELECTED;
		ASSERT_BOOL_EQ(drawEditIcon(state, &draw), true);
		ASSERT_BOOL_EQ(state->editIcon == cached, true);
		for (int y = 1; y < side; ++y) {
			for (int x = 1; x < side; ++x) {
				ASSERT_BOOL_EQ(GetPixel(memory, x, y) == normal[(y - 1) * side + x - 1], true);
			}
		}
		draw.itemState = ODS_FOCUS;
		ASSERT_BOOL_EQ(drawEditIcon(state, &draw), true);
		ASSERT_BOOL_EQ(state->editIcon == cached, true);
		unsigned focus = 0;
		for (int x = 1; x < side - 1; ++x) {
			focus += GetPixel(memory, x, 1) != normal[side + x];
		}
		ASSERT_BOOL_EQ(focus > 0, true);

		draw.itemState = ODS_DISABLED;
		ASSERT_BOOL_EQ(drawEditIcon(state, &draw), true);
		ASSERT_BOOL_EQ(state->editIcon != cached, true);
		ASSERT_BOOL_EQ(state->editIconColor == GetSysColor(COLOR_GRAYTEXT), true);
		unsigned gray = 0;
		unsigned drawn = 0;
		blue = 0;
		for (int y = 0; y < side; ++y) {
			for (int x = 0; x < side; ++x) {
				COLORREF pixel = GetPixel(memory, x, y);
				gray += pixel == GetSysColor(COLOR_GRAYTEXT);
				blue += pixel == RGB_BLUE;
				drawn += pixel != background && pixel != CLR_INVALID;
			}
		}
		ASSERT_BOOL_EQ(gray > 0 && blue == 0 && drawn > (unsigned)(side * side / 10), true);
		cached = state->editIcon;
		draw.itemState = 0;
		ASSERT_BOOL_EQ(drawEditIcon(state, &draw), true);
		ASSERT_BOOL_EQ(state->editIcon != cached && state->editIconColor == RGB_BLUE, true);

		cached = state->editIcon;
		state->editIconBackground ^= 1;
		ASSERT_BOOL_EQ(drawEditIcon(state, &draw), true);
		ASSERT_BOOL_EQ(state->editIcon != cached && state->editIconBackground == background, true);
		draw.rcItem.bottom = 0;
		ASSERT_BOOL_EQ(drawEditIcon(state, &draw), false);
		ASSERT_BOOL_EQ(state->editIcon != NULL, true);
	}
	state->dpi = originalDpi;
	if (old) {
		SelectObject(memory, old);
	}
	ASSERT_BOOL_EQ(DeleteObject(bitmap), true);
	ASSERT_BOOL_EQ(DeleteDC(memory), true);
	ASSERT_BOOL_EQ(ReleaseDC(window, dc), true);
}

static void finishTeamLoad(HWND window, WindowState *state) {
	ASSERT_BOOL_EQ(state->teamsThread != NULL, true);
	ASSERT_BOOL_EQ(WaitForSingleObject(state->teamsThread, 5000) == WAIT_OBJECT_0, true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_TIMER, TEAMS_TIMER, 0) == 0, true);
	ASSERT_BOOL_EQ(state->teamsThread == NULL, true);
}

// Types `text` into the side's picker and checks the listed labels, in order.
static void checkTeamFilter(
	HWND window,
	WindowState *state,
	unsigned side,
	const wchar_t *text,
	const wchar_t *const *expected,
	unsigned count
) {
	HWND picker = state->teamControls[side][TEAM_INPUT];
	wchar_t label[64];
	ASSERT_BOOL_EQ(SetWindowTextW(picker, text), true);
	ASSERT_BOOL_EQ(
		windowProcedure(window, WM_COMMAND, MAKEWPARAM(0, CBN_EDITCHANGE), (LPARAM)picker) == 0, true
	);
	ASSERT_BOOL_EQ(SendMessageW(picker, CB_GETCOUNT, 0, 0) == (LRESULT)count, true);
	for (unsigned i = 0; i < count; ++i) {
		ASSERT_BOOL_EQ(SendMessageW(picker, CB_GETLBTEXT, i, (LPARAM)label) > 0, true);
		ASSERT_INT_EQ(wcscmp(label, expected[i]), 0);
	}
	ASSERT_BOOL_EQ(GetWindowTextW(picker, label, 64) >= 0 && wcscmp(label, text) == 0, true);
}

static void checkTeamPicker(HWND window, WindowState *state, unsigned side) {
	ASSERT_BOOL_EQ(state->teamCount == 5 && !state->filteringTeams, true);
	// The list loads filtered by the current name: the home team (Aston Villa) is listed.
	HWND picker = state->teamControls[side][TEAM_INPUT];
	ASSERT_BOOL_EQ(SendMessageW(picker, CB_GETCOUNT, 0, 0) == (side ? 0 : 1), true);
	static const wchar_t *const all[] = {L"Aston Villa (12)",
		L"Luton Town (677)",
		L"Norwich City (691)",
		L"United (98)",
		L"United (99)"};
	checkTeamFilter(window, state, side, L"", all, 5);
	// Names starting with the text come first; IDs match too.
	static const wchar_t *const u[] = {L"United (98)", L"United (99)", L"Luton Town (677)"};
	checkTeamFilter(window, state, side, L"U", u, 3);
	static const wchar_t *const id[] = {L"Luton Town (677)"};
	checkTeamFilter(window, state, side, L"67", id, 1);
	checkTeamFilter(window, state, side, L"Bristol", NULL, 0);
	wchar_t picked[16];
	ASSERT_BOOL_EQ(pickedTeamId(state, L"United (99)", picked, 16), true);
	ASSERT_INT_EQ(wcscmp(picked, L"99"), 0);
	ASSERT_BOOL_EQ(pickedTeamId(state, L"United", picked, 16), false);
}

static void checkTeamEditor(HWND window, WindowState *state, unsigned side) {
	expectedSide = side;
	replacementInput = state->data;
	unsigned calls = replacementCalls;
	unsigned lists = teamLists;
	wchar_t originalTeam[FIXTURE_TEXT];
	wchar_t opponent[FIXTURE_TEXT];
	ASSERT_BOOL_EQ(widen(state->data->teams[side].name, originalTeam, FIXTURE_TEXT), true);
	ASSERT_BOOL_EQ(widen(state->data->teams[1 - side].name, opponent, FIXTURE_TEXT), true);
	const wchar_t *prefix = side ? L"Away: " : L"Home: ";
	const wchar_t *newTeam = side ? L"Luton Town" : L"Norwich City";
	const wchar_t *newHeading = side ? L"Away: Luton Town - New tactic [4-2-3-1]"
																	 : L"Home: Norwich City - New tactic [4-2-3-1]";
	wchar_t heading[2048] = {0};
	wchar_t text[2048] = {0};
	changeTab(window, state, 0);
	checkHeadingResize(window, state, side);
	layout(window, state);
	checkTeamLayout(window, state, side);
	checkTeamIcon(window, state, side);
	ASSERT_BOOL_EQ(GetWindowTextW(state->headings[side], heading, 2048) > 0, true);
	ASSERT_BOOL_EQ(wcsstr(heading, originalTeam) != NULL, true);
	checkTeamHeading(window, state, side, heading);
	ASSERT_BOOL_EQ(files_write(state->savedFilename, "original saved fixture", 22), true);
	wchar_t saved[FIXTURE_EXPORT_FILENAME_LENGTH];
	wcscpy(saved, state->savedFilename);
	const wchar_t *originalPath = state->path;
	teamListFailure = true;
	clickTeam(window, state, 1 - side, TEAM_ICON);
	ASSERT_BOOL_EQ(state->editingTeam[1 - side], true);
	clickTeam(window, state, side, TEAM_ICON);
	ASSERT_BOOL_EQ(state->editingTeam[side] && !state->editingTeam[1 - side], true);
	finishTeamLoad(window, state);
	ASSERT_BOOL_EQ(teamLists == lists + 1 && !state->teams && state->teamCount == 0, true);
	teamListFailure = false;
	ASSERT_BOOL_EQ(GetWindowTextW(state->headings[side], text, 2048) == 6, true);
	ASSERT_INT_EQ(wcscmp(text, prefix), 0);
	checkTeamHeading(window, state, side, prefix);
	ASSERT_BOOL_EQ(GetWindowTextW(state->teamControls[side][TEAM_INPUT], text, 2048) > 0, true);
	ASSERT_INT_EQ(wcscmp(text, originalTeam), 0);
	HWND teamEdit = FindWindowExW(state->teamControls[side][TEAM_INPUT], NULL, L"Edit", NULL);
	ASSERT_BOOL_EQ(SendMessageW(teamEdit, EM_GETLIMITTEXT, 0, 0) == 255, true);
	checkTeamLayout(window, state, side);
	state->dpi = 144;
	ASSERT_BOOL_EQ(SetWindowPos(window, NULL, 0, 0, 1350, 900, SWP_NOMOVE | SWP_NOZORDER), true);
	ASSERT_BOOL_EQ(setFonts(state), true);
	layout(window, state);
	checkTeamLayout(window, state, side);
	checkTeamHeading(window, state, side, prefix);
	state->dpi = 96;
	ASSERT_BOOL_EQ(SetWindowPos(window, NULL, 0, 0, 900, 600, SWP_NOMOVE | SWP_NOZORDER), true);
	ASSERT_BOOL_EQ(setFonts(state), true);
	layout(window, state);
	ASSERT_BOOL_EQ(SetWindowTextW(state->teamControls[side][TEAM_INPUT], L"Not submitted"), true);
	MSG key = {
		.hwnd = state->teamControls[side][TEAM_INPUT], .message = WM_KEYUP, .wParam = VK_ESCAPE};
	ASSERT_BOOL_EQ(!handleKey(window, state, &key) && state->editingTeam[side], true);
	key.message = WM_KEYDOWN;
	ASSERT_BOOL_EQ(handleKey(window, state, &key), true);
	ASSERT_BOOL_EQ(!state->editingTeam[side] && replacementCalls == calls, true);
	ASSERT_BOOL_EQ(
		GetWindowTextW(state->headings[side], text, 2048) > 0 && wcscmp(text, heading) == 0, true
	);
	checkTeamHeading(window, state, side, heading);
	ASSERT_INT_EQ(wcscmp(state->savedFilename, saved) == 0 && state->path == originalPath, true);
	clickTeam(window, state, side, TEAM_ICON);
	finishTeamLoad(window, state);
	ASSERT_BOOL_EQ(teamLists == lists + 2, true);
	checkTeamPicker(window, state, side);
	key.wParam = VK_RETURN;
	static const wchar_t *const invalid[] = {L"", L" \t", L"1\nteam=2"};
	for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
		ASSERT_BOOL_EQ(SetWindowTextW(state->teamControls[side][TEAM_INPUT], invalid[i]), true);
		ASSERT_BOOL_EQ(handleKey(window, state, &key), true);
		ASSERT_BOOL_EQ(
			!state->replacementThread && replacementCalls == calls && state->editingTeam[side], true
		);
		ASSERT_BOOL_EQ(GetWindowTextLengthW(state->teamControls[side][TEAM_ERROR]) > 0, true);
	}
	ASSERT_BOOL_EQ(paths_absolute(saved, expectedInput, HARNESS_PATH_LENGTH), true);
	replacementRelease = CreateEventW(NULL, TRUE, FALSE, NULL);
	ASSERT_BOOL_EQ(replacementRelease != NULL, true);
	expectedTeam = opponent;
	ASSERT_BOOL_EQ(SetWindowTextW(state->teamControls[side][TEAM_INPUT], expectedTeam), true);
	replacementResult = 1;
	int errors = errorMessages;
	unsigned simulations = simulationCalls;
	clickTeam(window, state, side, TEAM_CONFIRM);
	ASSERT_BOOL_EQ(state->replacementThread != NULL, true);
	HANDLE worker = state->replacementThread;
	ASSERT_BOOL_EQ(!IsWindowEnabled(state->teamControls[side][TEAM_CONFIRM]), true);
	ASSERT_BOOL_EQ(!IsWindowEnabled(state->teamControls[side][TEAM_CANCEL]), true);
	ASSERT_BOOL_EQ(!IsWindowEnabled(state->simulation[SIM_SUBMIT]), true);
	ASSERT_BOOL_EQ(!IsWindowEnabled(state->teamControls[1 - side][TEAM_ICON]), true);
	clickTeam(window, state, 1 - side, TEAM_ICON);
	ASSERT_BOOL_EQ(!state->editingTeam[1 - side], true);
	clickTeam(window, state, side, TEAM_CONFIRM);
	clickTeam(window, state, side, TEAM_CANCEL);
	clickSimulate(window, state);
	ASSERT_BOOL_EQ(state->replacementThread == worker && state->editingTeam[side], true);
	ASSERT_BOOL_EQ(simulationCalls == simulations, true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_CLOSE, 0, 0), 0);
	ASSERT_BOOL_EQ(IsWindow(window) && errorMessages == ++errors, true);
	ASSERT_BOOL_EQ(SetEvent(replacementRelease), true);
	ASSERT_BOOL_EQ(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0, true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_TIMER, REPLACE_TIMER, 0) == 0, true);
	ASSERT_BOOL_EQ(
		replacementCalls == calls + 1 && !state->replacementThread && state->editingTeam[side], true
	);
	ASSERT_BOOL_EQ(GetWindowTextW(state->teamControls[side][TEAM_ERROR], text, 2048) > 0, true);
	ASSERT_INT_EQ(
		wcscmp(text, side ? L"error: that is the home team" : L"error: that is the away team"), 0
	);
	ASSERT_BOOL_EQ(widen(state->data->teams[side].name, text, 2048), true);
	ASSERT_INT_EQ(wcscmp(text, originalTeam), 0);
	ASSERT_INT_EQ(wcscmp(state->savedFilename, saved) == 0 && state->path == originalPath, true);
	ASSERT_BOOL_EQ(fileMissing(replacementOutput), true);
	HDC dc = GetDC(state->teamControls[side][TEAM_ERROR]);
	ASSERT_BOOL_EQ(
		windowProcedure(
			window, WM_CTLCOLORSTATIC, (WPARAM)dc, (LPARAM)state->teamControls[side][TEAM_ERROR]
		) == (LRESULT)GetSysColorBrush(COLOR_WINDOW),
		true
	);
	ASSERT_BOOL_EQ(GetTextColor(dc) == RGB(255, 0, 0), true);
	ASSERT_BOOL_EQ(ReleaseDC(state->teamControls[side][TEAM_ERROR], dc), true);
	ASSERT_BOOL_EQ(
		IsWindowEnabled(state->teamControls[side][TEAM_CONFIRM]) &&
			IsWindowEnabled(state->teamControls[side][TEAM_CANCEL]),
		true
	);
	checkTeamLayout(window, state, side);
	changeTab(window, state, 1);
	changeTab(window, state, 0);

	replacementResult = 0;
	replacementLoadFailure = true;
	expectedTeam = newTeam;
	ASSERT_BOOL_EQ(SetWindowTextW(state->teamControls[side][TEAM_INPUT], expectedTeam), true);
	clickTeam(window, state, side, TEAM_CONFIRM);
	ASSERT_BOOL_EQ(state->replacementThread != NULL, true);
	ASSERT_BOOL_EQ(WaitForSingleObject(state->replacementThread, 5000) == WAIT_OBJECT_0, true);
	checkReplacement(window, state);
	ASSERT_BOOL_EQ(state->editingTeam[side], true);
	ASSERT_BOOL_EQ(widen(state->data->teams[side].name, text, 2048), true);
	ASSERT_INT_EQ(wcscmp(text, originalTeam), 0);
	ASSERT_BOOL_EQ(GetWindowTextW(state->teamControls[side][TEAM_ERROR], text, 2048) > 0, true);
	ASSERT_INT_EQ(wcscmp(text, L"cannot read replacement fixture"), 0);
	ASSERT_BOOL_EQ(fileMissing(replacementOutput), true);
	replacementLoadFailure = false;
	for (unsigned i = 0; i < 2; ++i) {
		// The second is picked from the list: its ID is submitted.
		expectedTeam = i ? (side ? L"677" : L"691") : newTeam;
		const wchar_t *typed = i ? (side ? L"Luton Town (677)" : L"Norwich City (691)") : expectedTeam;
		ASSERT_BOOL_EQ(SetWindowTextW(state->teamControls[side][TEAM_INPUT], typed), true);
		if (i) {
			ASSERT_BOOL_EQ(paths_absolute(state->path, expectedInput, HARNESS_PATH_LENGTH), true);
		}
		wchar_t previous[HARNESS_PATH_LENGTH];
		wcscpy(previous, state->replacementPath);
		clickTeam(window, state, side, TEAM_CONFIRM);
		ASSERT_BOOL_EQ(state->replacementThread != NULL, true);
		if (i) {
			changeTab(window, state, 1);
		}
		ASSERT_BOOL_EQ(WaitForSingleObject(state->replacementThread, 5000) == WAIT_OBJECT_0, true);
		checkReplacement(window, state);
		ASSERT_BOOL_EQ(
			!state->replacementThread && !state->editingTeam[side] && state->temporary, true
		);
		ASSERT_BOOL_EQ(!state->savedFilename[0] && !state->missing, true);
		ASSERT_INT_EQ(wcscmp(state->path, replacementOutput), 0);
		if (previous[0]) {
			ASSERT_BOOL_EQ(fileMissing(previous), true);
		}
		checkContents(state->path, "{\"replacement\":true}");
		checkContents(saved, "original saved fixture");
		firstLine(state->metadata, L"This fixture object is not saved. Click here to export it");
		changeTab(window, state, 0);
		ASSERT_BOOL_EQ(GetWindowTextW(state->headings[side], text, 2048) > 0, true);
		ASSERT_INT_EQ(wcscmp(text, newHeading), 0);
		checkTeamHeading(window, state, side, newHeading);
		ASSERT_BOOL_EQ(widen(state->data->teams[1 - side].name, text, 2048), true);
		ASSERT_INT_EQ(wcscmp(text, opponent), 0);
		ASSERT_BOOL_EQ(ListView_GetItemCount(state->lists[side]) == FIXTURE_SLOTS + 1, true);
		ASSERT_BOOL_EQ(
			GetWindowLongPtrW(state->pitches[side], GWLP_USERDATA) == (LONG_PTR)&state->data->teams[side],
			true
		);
		ASSERT_BOOL_EQ(IsWindowEnabled(state->simulation[SIM_SUBMIT]), true);
		clickTeam(window, state, side, TEAM_ICON);
		clickTeam(window, state, side, TEAM_CANCEL);
		ASSERT_BOOL_EQ(GetWindowTextW(state->headings[side], text, 2048) > 0, true);
		ASSERT_INT_EQ(wcscmp(text, newHeading), 0);
		checkTeamHeading(window, state, side, newHeading);
		if (!i) {
			clickTeam(window, state, side, TEAM_ICON);
		}
	}
	ASSERT_BOOL_EQ(
		replacementCalls == calls + 4 && teamLists == lists + 2 && !state->teamsThread, true
	);
	for (unsigned exported = 0; exported < 2; ++exported) {
		if (exported) {
			exportFixture(window, state);
			ASSERT_BOOL_EQ(!state->temporary, true);
			wchar_t expectedFilename[FIXTURE_EXPORT_FILENAME_LENGTH];
			ASSERT_BOOL_EQ(
				fixtureExport_filename(
					state->data, 12345, expectedFilename, FIXTURE_EXPORT_FILENAME_LENGTH
				),
				true
			);
			ASSERT_INT_EQ(wcscmp(state->savedFilename, expectedFilename), 0);
			checkContents(state->savedFilename, "{\"replacement\":true}");
		}
		ASSERT_BOOL_EQ(
			paths_absolute(
				exported ? state->savedFilename : state->path, expectedInput, HARNESS_PATH_LENGTH
			),
			true
		);
		simulationResult = 0;
		clickSimulate(window, state);
		ASSERT_BOOL_EQ(state->simulationThread != NULL, true);
		ASSERT_BOOL_EQ(!IsWindowEnabled(state->teamControls[side][TEAM_ICON]), true);
		clickTeam(window, state, side, TEAM_ICON);
		ASSERT_BOOL_EQ(!state->editingTeam[side], true);
		ASSERT_BOOL_EQ(WaitForSingleObject(state->simulationThread, 5000) == WAIT_OBJECT_0, true);
		checkSimulation(window, state);
		ASSERT_BOOL_EQ(IsWindowEnabled(state->teamControls[side][TEAM_ICON]), true);
	}
	ASSERT_BOOL_EQ(errorMessages == errors, true);
	ASSERT_BOOL_EQ(CloseHandle(replacementRelease), true);
	ASSERT_BOOL_EQ(DeleteFileW(saved), true);
	ASSERT_BOOL_EQ(DeleteFileW(state->savedFilename), true);
	ASSERT_BOOL_EQ(DeleteFileW(state->replacementPath), true);
	state->replacementPath[0] = 0;
	replacementInput = NULL;
	freeChoices(state->teams, state->teamCount);
	state->teams = NULL;
	state->teamCount = 0;
}

static void finishPlayerLoad(HWND window, WindowState *state) {
	ASSERT_BOOL_EQ(state->playersThread != NULL, true);
	ASSERT_BOOL_EQ(WaitForSingleObject(state->playersThread, 5000) == WAIT_OBJECT_0, true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_TIMER, PLAYERS_TIMER, 0) == 0, true);
	ASSERT_BOOL_EQ(state->playersThread == NULL, true);
}

// Types `text` into the prompt's new player field and checks the labels listed once the typing
// pauses, in order.
static void checkPlayerFilter(
	HWND dialog,
	const wchar_t *text,
	const wchar_t *const *expected,
	unsigned count
) {
	HWND picker = GetDlgItem(dialog, SWAP_PROMPT_NEW_PLAYER);
	wchar_t label[PLAYER_LABEL_LENGTH];
	ASSERT_BOOL_EQ(SetWindowTextW(picker, text), true);
	SendMessageW(
		dialog, WM_COMMAND, MAKEWPARAM(SWAP_PROMPT_NEW_PLAYER, CBN_EDITCHANGE), (LPARAM)picker
	);
	// The list waits for the delay: its timer is pending.
	ASSERT_BOOL_EQ(KillTimer(dialog, SWAP_FILTER_TIMER), true);
	SendMessageW(dialog, WM_TIMER, SWAP_FILTER_TIMER, 0);
	ASSERT_BOOL_EQ(SendMessageW(picker, CB_GETCOUNT, 0, 0) == (LRESULT)count, true);
	for (unsigned i = 0; i < count; ++i) {
		ASSERT_BOOL_EQ(SendMessageW(picker, CB_GETLBTEXT, i, (LPARAM)label) > 0, true);
		ASSERT_INT_EQ(wcscmp(label, expected[i]), 0);
	}
	ASSERT_BOOL_EQ(GetWindowTextW(picker, label, PLAYER_LABEL_LENGTH) >= 0, true);
	ASSERT_INT_EQ(wcscmp(label, text), 0);
}

// Name search in the swap prompt's new player field, on the loaded player list.
static void checkPlayerSearch(HWND window, WindowState *state) {
	ASSERT_BOOL_EQ(state->playerCount == 5, true);
	wchar_t folded[16];
	ASSERT_BOOL_EQ(foldText(L"ÆßŒéŁ", folded, 16), true);
	ASSERT_INT_EQ(wcscmp(folded, L"aessoeel"), 0);
	ASSERT_BOOL_EQ(foldText(L"Æß", folded, 4), false);

	DialogTemplate dialogTemplate;
	ASSERT_BOOL_EQ(swapPromptTemplate(&dialogTemplate), true);
	SwapPrompt prompt = {.state = state, .name = "Keeper & Co", .block = 0};
	HWND dialog = CreateDialogIndirectParamW(
		GetModuleHandleW(NULL),
		(LPCDLGTEMPLATEW)dialogTemplate.bytes,
		window,
		swapPromptProcedure,
		(LPARAM)&prompt
	);
	ASSERT_BOOL_EQ(dialog != NULL && state->swapPrompt == dialog, true);
	// The label names the swapped-out player; "&" is shown, not taken as a shortcut key.
	wchar_t label[64];
	ASSERT_BOOL_EQ(GetDlgItemTextW(dialog, SWAP_PROMPT_NEW_LABEL, label, 64) > 0, true);
	ASSERT_INT_EQ(wcscmp(label, L"Swap Keeper & Co for..."), 0);
	ASSERT_BOOL_EQ(
		GetWindowLongW(GetDlgItem(dialog, SWAP_PROMPT_NEW_LABEL), GWL_STYLE) & SS_NOPREFIX, true
	);

	static const wchar_t odegaard[] = L"Martin Ødegaard – Arsenal (40347)";
	static const wchar_t pele[] = L"Pelé (Edson Arantes do Nascimento) (1001)";
	// Fewer than three characters, or digits (a unique ID), list nothing.
	checkPlayerFilter(dialog, L"od", NULL, 0);
	checkPlayerFilter(dialog, L"40347", NULL, 0);
	// Accents are ignored either way; a name starting with the text comes first.
	static const wchar_t *const ode[] = {odegaard, L"Jan Bodegaard (5005)"};
	checkPlayerFilter(dialog, L"Ode", ode, 2);
	checkPlayerFilter(dialog, L"øDE", ode, 2);
	static const wchar_t *const muller[] = {L"Thomas Müller – FC Bayern (2002)"};
	checkPlayerFilter(dialog, L"muller", muller, 1);
	static const wchar_t *const lukasz[] = {L"Łukasz Fabiański – West Ham (3003)"};
	checkPlayerFilter(dialog, L"lukasz fab", lukasz, 1);
	// The common name leads the label, and it or any name can be searched.
	static const wchar_t *const nascimento[] = {pele};
	checkPlayerFilter(dialog, L"pele", nascimento, 1);
	checkPlayerFilter(dialog, L"nasc", nascimento, 1);
	checkPlayerFilter(dialog, L"Nobody", NULL, 0);

	// Text typed while the list loads is matched once it arrives.
	Choice *players = state->players;
	state->players = NULL;
	checkPlayerFilter(dialog, L"ode", NULL, 0);
	state->players = players;
	SendMessageW(dialog, WM_SWAP_PLAYERS, 0, 0);
	ASSERT_BOOL_EQ(SendDlgItemMessageW(dialog, SWAP_PROMPT_NEW_PLAYER, CB_GETCOUNT, 0, 0) == 2, true);

	// A label picked from the list gives its ID; free text that is not one is refused.
	int errors = errorMessages;
	ASSERT_BOOL_EQ(SetDlgItemTextW(dialog, SWAP_PROMPT_NEW_PLAYER, odegaard), true);
	ASSERT_BOOL_EQ(readSwapPrompt(dialog, &prompt), true);
	ASSERT_BOOL_EQ(wcscmp(prompt.id, L"40347") == 0 && prompt.block == 0, true);
	ASSERT_BOOL_EQ(SetDlgItemTextW(dialog, SWAP_PROMPT_NEW_PLAYER, L"Martin Odegaard"), true);
	ASSERT_BOOL_EQ(readSwapPrompt(dialog, &prompt), false);
	ASSERT_BOOL_EQ(errorMessages == errors + 1, true);
	ASSERT_BOOL_EQ(DestroyWindow(dialog), true);
	ASSERT_BOOL_EQ(state->swapPrompt == NULL, true);
}

// Selects (or deselects) the away team's row of player block `block`, as clicking it would.
static void selectSwapRow(HWND window, WindowState *state, unsigned block, bool selected) {
	int row = (int)block + (state->data->teams[1].lineupKnown ? 0 : FIXTURE_SLOTS);
	UINT itemState = selected ? LVIS_SELECTED : 0;
	ListView_SetItemState(state->lists[1], row, itemState, LVIS_SELECTED);
	NMLISTVIEW change = {.hdr = {.hwndFrom = state->lists[1], .code = (UINT)LVN_ITEMCHANGED},
		.iItem = row,
		.uChanged = LVIF_STATE,
		.uNewState = itemState,
		.uOldState = LVIS_SELECTED ^ itemState,
		.lParam = (LPARAM)block + 1};
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&change) == 0, true);
	ASSERT_BOOL_EQ(state->selectedPlayers[1][block] == selected, true);
}

// Clicks a side's "Swap player" button.
static void clickSwap(HWND window, const WindowState *state, unsigned side) {
	ASSERT_BOOL_EQ(
		windowProcedure(
			window, WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), (LPARAM)state->swapButtons[side]
		) == 0,
		true
	);
}

static void checkPlayerSwap(HWND window, WindowState *state) {
	FixtureTeam *team = &state->data->teams[1];
	team->lineupKnown = false;
	team->playerCount = (FixtureNumber){.value = 3, .known = true};
	strcpy(team->players[0].name, "Keeper");
	strcpy(team->players[2].name, "Striker");
	team->players[0].present = true;
	team->players[1].present = false;
	team->players[2].present = true;
	ASSERT_BOOL_EQ(fillList(state, 1), true);

	// The button sits at the right of the team's heading line, on the Squads tab only.
	changeTab(window, state, 1);
	ASSERT_BOOL_EQ(!controlVisible(state->swapButtons[1]), true);
	changeTab(window, state, 0);
	for (unsigned side = 0; side < 2; ++side) {
		wchar_t label[32];
		ASSERT_BOOL_EQ(controlVisible(state->swapButtons[side]), true);
		ASSERT_BOOL_EQ(GetWindowTextW(state->swapButtons[side], label, 32) > 0, true);
		ASSERT_INT_EQ(wcscmp(label, L"Swap player"), 0);
		RECT swap = controlBounds(window, state->swapButtons[side]);
		RECT heading = controlBounds(window, state->headings[side]);
		RECT list = controlBounds(window, state->lists[side]);
		ASSERT_INT_EQ(swap.right, list.right);
		ASSERT_INT_EQ(swap.top, heading.top);
		ASSERT_BOOL_EQ(heading.right <= swap.left, true);
	}

	// The swapped-out player is the selected row: the button waits for exactly one.
	unsigned prompts = swapPrompts;
	int errors = errorMessages;
	swapButton = IDCANCEL;
	swapEntry = L"123";
	ASSERT_BOOL_EQ(IsWindowEnabled(state->swapButtons[1]), false);
	clickSwap(window, state, 1);
	ASSERT_BOOL_EQ(swapPrompts == prompts, true);
	selectSwapRow(window, state, 0, true);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->swapButtons[1]), true);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->swapButtons[0]), false);
	selectSwapRow(window, state, 2, true);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->swapButtons[1]), false);
	clickSwap(window, state, 1);
	ASSERT_BOOL_EQ(swapPrompts == prompts, true);
	selectSwapRow(window, state, 0, false);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->swapButtons[1]), true);

	// Cancel or an invalid ID leave the fixture as it is.
	// The first prompt starts loading the player list; a failure is retried by the next.
	unsigned lists = playerLists;
	playerListFailure = true;
	clickSwap(window, state, 1);
	ASSERT_BOOL_EQ(swapPrompts == prompts + 1 && !state->replacementThread, true);
	ASSERT_INT_EQ(wcscmp(swapLabel, L"Swap Striker for..."), 0);
	finishPlayerLoad(window, state);
	ASSERT_BOOL_EQ(playerLists == lists + 1 && !state->players && state->playerCount == 0, true);
	playerListFailure = false;
	clickSwap(window, state, 1);
	finishPlayerLoad(window, state);
	clickSwap(window, state, 1); // loaded: not fetched again
	ASSERT_BOOL_EQ(playerLists == lists + 2 && !state->playersThread, true);
	prompts += 2;
	checkPlayerSearch(window, state);
	errors = errorMessages;
	swapButton = IDOK;
	static const wchar_t *const invalid[] = {L"", L"0", L"4294967296"};
	for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
		swapEntry = invalid[i];
		clickSwap(window, state, 1);
		ASSERT_BOOL_EQ(!state->replacementThread && errorMessages == ++errors, true);
	}
	ASSERT_BOOL_EQ(swapCalls == 0, true);

	// Confirm injects into a temporary copy, shown as unsaved; the source is unchanged.
	const wchar_t *source = state->savedFilename[0] ? state->savedFilename : state->path;
	ASSERT_BOOL_EQ(paths_absolute(source, expectedInput, HARNESS_PATH_LENGTH), true);
	swapRelease = CreateEventW(NULL, TRUE, FALSE, NULL);
	ASSERT_BOOL_EQ(swapRelease != NULL, true);
	expectedBlock = L"away.player[2]"; // the selected row's block
	expectedSide = 1;
	// An unknown unique ID; then a player already in the fixture, refused until "Allow duplicates?"
	// is ticked, picked by the label from the name search.
	static const int results[] = {1, 2, 0};
	for (unsigned attempt = 0; attempt < 3; ++attempt) {
		int failed = results[attempt] != 0;
		swapEntry = attempt == 0 ? L"2000040347" : L"Martin Ødegaard – Arsenal (40347)";
		expectedPerson = attempt == 0 ? L"2000040347" : L"40347";
		swapDuplicates = attempt == 2;
		expectedAllowDuplicate = swapDuplicates;
		swapResult = results[attempt];
		replacementInput = state->data;
		ASSERT_BOOL_EQ(ResetEvent(swapRelease), true);
		clickSwap(window, state, 1);
		ASSERT_BOOL_EQ(state->replacementThread != NULL, true);
		ASSERT_BOOL_EQ(!IsWindowEnabled(state->simulation[SIM_SUBMIT]), true);
		ASSERT_BOOL_EQ(
			!IsWindowEnabled(state->swapButtons[0]) && !IsWindowEnabled(state->swapButtons[1]), true
		);
		clickSwap(window, state, 0); // busy: no second prompt
		ASSERT_BOOL_EQ(swapPrompts == prompts + 5 + attempt, true);
		ASSERT_BOOL_EQ(SetEvent(swapRelease), true);
		ASSERT_BOOL_EQ(WaitForSingleObject(state->replacementThread, 5000) == WAIT_OBJECT_0, true);
		checkReplacement(window, state);
		// A failed swap keeps the selected row; the swapped fixture starts with none.
		ASSERT_BOOL_EQ(!state->replacementThread, true);
		ASSERT_BOOL_EQ(IsWindowEnabled(state->swapButtons[1]) == failed, true);
		ASSERT_BOOL_EQ(IsWindowEnabled(state->simulation[SIM_SUBMIT]), true);
		if (failed) {
			ASSERT_BOOL_EQ(errorMessages == ++errors && fileMissing(replacementOutput), true);
			// The refusal points at the checkbox rather than the command line option.
			ASSERT_BOOL_EQ(
				(wcsstr(lastError, L"tick \"Allow duplicates?\" to swap them in anyway") != NULL) ==
					(results[attempt] == 2),
				true
			);
		} else {
			ASSERT_BOOL_EQ(errorMessages == errors && state->temporary, true);
			ASSERT_INT_EQ(wcscmp(state->path, replacementOutput), 0);
			checkContents(state->path, "{\"swapped\":true}");
			firstLine(state->metadata, L"This fixture object is not saved. Click here to export it");
		}
	}
	ASSERT_BOOL_EQ(swapCalls == 3, true);
	swapDuplicates = false;
	expectedAllowDuplicate = false;
	ASSERT_BOOL_EQ(CloseHandle(swapRelease), true);
	replacementInput = NULL;
	freeChoices(state->players, state->playerCount);
	state->players = NULL;
	state->playerCount = 0;
}

static void checkFonts(HWND window, WindowState *state) {
	static const UINT resolutions[] = {96, 120, 144, 192};
	for (unsigned available = 0; available < 2; ++available) {
		calibriInstalled = available != 0;
		for (unsigned i = 0; i < sizeof resolutions / sizeof resolutions[0]; ++i) {
			state->dpi = resolutions[i];
			ASSERT_BOOL_EQ(setFonts(state), true);
			LOGFONTW heading = {0};
			LOGFONTW body = {0};
			ASSERT_INT_EQ(GetObjectW(state->headingFont, sizeof heading, &heading), sizeof heading);
			ASSERT_INT_EQ(GetObjectW(state->font, sizeof body, &body), sizeof body);
			ASSERT_INT_EQ(wcscmp(heading.lfFaceName, calibriInstalled ? L"Calibri" : L"Segoe UI"), 0);
			ASSERT_INT_EQ(wcscmp(body.lfFaceName, L"Segoe UI"), 0);
			ASSERT_INT_EQ(heading.lfHeight, -MulDiv(13, (int)state->dpi, 72));
			ASSERT_INT_EQ(heading.lfWeight, FW_SEMIBOLD);
			ASSERT_INT_EQ(body.lfHeight, -MulDiv(10, (int)state->dpi, 72));
			for (unsigned side = 0; side < 2; ++side) {
				ASSERT_BOOL_EQ(
					(HFONT)SendMessageW(state->headings[side], WM_GETFONT, 0, 0) == state->headingFont, true
				);
			}
			state->metadataHeight = scaled(state, 110);
			layout(window, state);
			checkFileButtonLayout(window, state);
			checkTeamLayout(window, state, 0);
			checkTeamLayout(window, state, 1);
		}
	}
	calibriInstalled = false;
	state->dpi = 96;
	state->metadataHeight = scaled(state, 110);
	ASSERT_BOOL_EQ(setFonts(state), true);
}

static void checkVenueForm(HWND window, WindowState *state) {
	int errors = errorMessages;
	for (unsigned i = 0; i < VENUE_FIELD_COUNT; ++i) {
		ASSERT_BOOL_EQ(IsWindowEnabled(state->venueInputs[i]), false);
	}
	const uint32_t initial[] = {
		1116156723,
		1121071923,
		3211914117,
		1112666544,
		42000,
		40000,
		30000,
		2000,
		30000,
		8,
		200,
	};
	for (unsigned i = 0; i < VENUE_FIELD_COUNT; ++i) {
		state->data->venueValues[i] = (FixtureNumber){.value = initial[i], .known = true};
	}
	ASSERT_BOOL_EQ(setVenue(state), true);
	changeTab(window, state, 1);
	HWND surface = state->venueInputs[VENUE_SURFACE];
	ASSERT_INT_EQ((int)SendMessageW(surface, CB_GETCOUNT, 0, 0), 2);
	ASSERT_INT_EQ((int)SendMessageW(surface, CB_GETCURSEL, 0, 0), 1);
	ASSERT_INT_EQ((int)SendMessageW(surface, CB_GETITEMDATA, 0, 0), 1);
	ASSERT_INT_EQ((int)SendMessageW(surface, CB_GETITEMDATA, 1, 0), 8);
	FixtureNumber values[VENUE_FIELD_COUNT];
	ASSERT_BOOL_EQ(readVenue(window, state, values), true);
	for (unsigned i = 0; i < VENUE_FIELD_COUNT; ++i) {
		ASSERT_BOOL_EQ(values[i].value == initial[i], true);
		ASSERT_BOOL_EQ(IsWindowEnabled(state->venueInputs[i]), true);
		RECT label = controlBounds(window, state->venueLabels[i]);
		RECT input = controlBounds(window, state->venueInputs[i]);
		ASSERT_BOOL_EQ(label.right < input.left && input.top <= label.top, true);
		ASSERT_BOOL_EQ(
			(HFONT)SendMessageW(state->venueInputs[i], WM_GETFONT, 0, 0) == state->font, true
		);
	}
	static const struct {
		unsigned field;
		const wchar_t *text;
	} invalid[] = {
		{VENUE_WIDTH, L""},
		{VENUE_WIDTH, L"nan"},
		{VENUE_LENGTH, L"0"},
		{VENUE_LONGITUDE, L"-181"},
		{VENUE_LATITUDE, L"91"},
		{VENUE_CAPACITY, L"4294967296"},
		{VENUE_HOME_FANS, L"-1"},
		{VENUE_HOME_FANS, L"1.5"},
		{VENUE_HOME_FANS, L"41000"},
		{VENUE_SEATS, L"42001"},
		{VENUE_CONDITION, L"256"},
	};
	for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
		ASSERT_BOOL_EQ(setVenue(state), true);
		ASSERT_BOOL_EQ(SetWindowTextW(state->venueInputs[invalid[i].field], invalid[i].text), true);
		ASSERT_BOOL_EQ(readVenue(window, state, values), false);
		ASSERT_INT_EQ(errorMessages, ++errors);
	}
	ASSERT_BOOL_EQ(setVenue(state), true);
	SendMessageW(surface, CB_SETCURSEL, (WPARAM)-1, 0);
	ASSERT_BOOL_EQ(readVenue(window, state, values), false);
	ASSERT_INT_EQ(errorMessages, ++errors);
	ASSERT_BOOL_EQ(setVenue(state), true);
	SetWindowTextW(state->venueInputs[VENUE_HOME_FANS], L"40000");
	SetWindowTextW(state->venueInputs[VENUE_CONDITION], L"255");
	SetWindowTextW(state->venueInputs[VENUE_WIDTH], L"72.5");
	SetWindowTextW(state->venueInputs[VENUE_LONGITUDE], L"-1.89");
	SendMessageW(surface, CB_SETCURSEL, 0, 0);
	ASSERT_BOOL_EQ(readVenue(window, state, values), true);
	ASSERT_BOOL_EQ(values[VENUE_WIDTH].value == fixtureData_fromFloat(72.5f), true);
	ASSERT_BOOL_EQ(values[VENUE_LONGITUDE].value == fixtureData_fromFloat(-1.89f), true);
	ASSERT_BOOL_EQ(
		values[VENUE_HOME_FANS].value == 40000 && values[VENUE_CONDITION].value == 255, true
	);
	ASSERT_BOOL_EQ(values[VENUE_SURFACE].value == 1, true);
	windowProcedure(
		window, WM_COMMAND, MAKEWPARAM(0, EN_CHANGE), (LPARAM)state->venueInputs[VENUE_WIDTH]
	);
	ASSERT_BOOL_EQ(state->venueDirty, true);
	firstLine(state->metadata, L"Viewing fixture: temp-fixture.json (unsaved venue edits)");
	unsigned prompts = discardPrompts;
	discardAnswer = IDNO;
	ASSERT_BOOL_EQ(closeBlocked(window, state), true);
	discardAnswer = IDYES;
	ASSERT_BOOL_EQ(closeBlocked(window, state), false);
	ASSERT_BOOL_EQ(discardPrompts == prompts + 2, true);
	discardAnswer = IDNO;
	enableVenue(state, FALSE);
	for (unsigned i = 0; i < VENUE_FIELD_COUNT; ++i) {
		ASSERT_BOOL_EQ(IsWindowEnabled(state->venueInputs[i]), false);
	}
	enableVenue(state, TRUE);
	SetWindowTextW(state->venueInputs[VENUE_SEATS], L"42001");
	ASSERT_BOOL_EQ(startFileJob(window, state, L"venue.json", true, false), false);
	ASSERT_BOOL_EQ(state->fileThread == NULL && state->venueDirty, true);
	ASSERT_INT_EQ(errorMessages, ++errors);
	clickSimulate(window, state);
	ASSERT_BOOL_EQ(state->simulationThread == NULL && state->venueDirty, true);
	ASSERT_INT_EQ(errorMessages, ++errors);
	memset(state->data->venueValues, 0, sizeof state->data->venueValues);
	ASSERT_BOOL_EQ(setVenue(state), true);
}

static void checkPlayerControls(HWND window, WindowState *state) {
	FixtureData *original = malloc(sizeof *original);
	ASSERT_BOOL_EQ(original != NULL, true);
	if (!original) {
		return;
	}
	*original = *state->data;
	ByteBuffer json = {0};
	fixtureTest_config(&json);
	char error[256];
	ASSERT_BOOL_EQ(
		fixtureData_read(buffer_string(&json), json.length, state->data, error, sizeof error), true
	);
	buffer_free(&json);
	state->data->teams[0].players[1].name[0] = 0;
	for (unsigned side = 0; side < 2; ++side) {
		ASSERT_BOOL_EQ(fillList(state, side), true);
		HWND list = state->lists[side];
		wchar_t text[32];
		LVCOLUMNW column = {.mask = LVCF_TEXT, .pszText = text, .cchTextMax = 32};
		ASSERT_BOOL_EQ(SendMessageW(list, LVM_GETCOLUMNW, 0, (LPARAM)&column), true);
		ASSERT_INT_EQ(wcscmp(text, L"Slot"), 0);
		ASSERT_INT_EQ(Header_GetItemCount(ListView_GetHeader(list)), CELL_COUNT);
		ASSERT_BOOL_EQ(ListView_GetExtendedListViewStyle(list) & LVS_EX_CHECKBOXES, false);
		ASSERT_BOOL_EQ(GetWindowLongW(list, GWL_STYLE) & LVS_SINGLESEL, false);
		ASSERT_BOOL_EQ(GetWindowLongW(list, GWL_STYLE) & LVS_SHOWSELALWAYS, true);
		for (unsigned button = 0; button < PLAYER_BUTTON_COUNT; ++button) {
			ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[side][button]), false);
			RECT heading = controlBounds(window, state->headings[side]);
			RECT bounds = controlBounds(window, state->playerButtons[side][button]);
			ASSERT_INT_EQ(bounds.top, heading.top);
			ASSERT_BOOL_EQ(bounds.left > heading.right, true);
			// The player buttons sit left of "Swap player".
			ASSERT_BOOL_EQ(bounds.right < controlBounds(window, state->swapButtons[side]).left, true);
		}
	}
	ASSERT_INT_EQ(ListView_GetItemCount(state->lists[0]), 12);
	ASSERT_INT_EQ(ListView_GetItemCount(state->lists[1]), 12 + FIXTURE_SLOTS);
	ASSERT_BOOL_EQ(ListView_GetItemState(state->lists[0], 1, LVIS_SELECTED) == 0, true);
	ASSERT_BOOL_EQ(ListView_GetItemState(state->lists[1], 0, LVIS_SELECTED) == 0, true);
	NMLISTVIEW unknown = {.hdr = {.hwndFrom = state->lists[1], .code = (UINT)LVN_ITEMCHANGED},
		.iItem = 0,
		.uChanged = LVIF_STATE,
		.uNewState = LVIS_SELECTED};
	ListView_SetItemState(state->lists[1], 0, LVIS_SELECTED, LVIS_SELECTED);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&unknown) == 0, true);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[1][0]), false);
	for (unsigned side = 0; side < 2; ++side) {
		unsigned row = side ? FIXTURE_SLOTS : 0;
		ASSERT_BOOL_EQ(ListView_GetItemState(state->lists[side], row, LVIS_SELECTED) == 0, true);
		ListView_SetItemState(state->lists[side], row, LVIS_SELECTED, LVIS_SELECTED);
		NMLISTVIEW selected = {.hdr = {.hwndFrom = state->lists[side], .code = (UINT)LVN_ITEMCHANGED},
			.iItem = (int)row,
			.uChanged = LVIF_STATE,
			.uNewState = LVIS_SELECTED,
			.lParam = 1};
		ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&selected) == 0, true);
		ASSERT_BOOL_EQ(state->selectedPlayers[side][0], true);
		ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[side][0]), true);
		if (!side) {
			ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[1][0]), false);
		}
	}
	state->selectedPlayers[0][11] = true;
	ASSERT_BOOL_EQ(fillList(state, 0), true);
	ASSERT_BOOL_EQ(ListView_EnsureVisible(state->lists[0], 11, FALSE), true);
	int firstVisible = ListView_GetTopIndex(state->lists[0]);
	for (unsigned button = 0; button < PLAYER_BUTTON_COUNT; ++button) {
		ASSERT_BOOL_EQ(
			windowProcedure(
				window, WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), (LPARAM)state->playerButtons[0][button]
			) == 0,
			true
		);
	}
	for (unsigned i = 0; i < 12; ++i) {
		FixturePlayer *player = &state->data->teams[0].players[i];
		bool changed = i == 0 || i == 11;
		ASSERT_BOOL_EQ(player->morale.value == (changed ? 20U : 12U), true);
		ASSERT_BOOL_EQ(player->condition.value == (changed ? 10000U : 9876U), true);
		ASSERT_BOOL_EQ(player->sharpness[0].value == (changed ? 10000U : 8125U), true);
		ASSERT_BOOL_EQ(player->sharpness[1].value == (changed ? 10000U : 5650U), true);
		ASSERT_BOOL_EQ(player->fatigue.value == (changed ? 0U : 65535U), true);
		ASSERT_BOOL_EQ(
			state->playerEdits.players[0][i] ==
				(changed ? FIXTURE_MAX_HAPPINESS | FIXTURE_MAX_CONDITION : 0),
			true
		);
	}
	ASSERT_BOOL_EQ(state->data->teams[1].players[0].morale.value == 12, true);
	ASSERT_BOOL_EQ(ListView_GetItemState(state->lists[0], 0, LVIS_SELECTED), true);
	ASSERT_BOOL_EQ(ListView_GetItemState(state->lists[0], 11, LVIS_SELECTED), true);
	ASSERT_INT_EQ(ListView_GetTopIndex(state->lists[0]), firstVisible);
	static const wchar_t *const expected[] = {L"20", L"100.00%", L"100.00%", L"0"};
	for (unsigned i = 0; i < 4; ++i) {
		wchar_t text[64];
		LVITEMW cell = {.iSubItem = (int)i + 5, .pszText = text, .cchTextMax = 64};
		ASSERT_BOOL_EQ(SendMessageW(state->lists[0], LVM_GETITEMTEXTW, 11, (LPARAM)&cell) > 0, true);
		ASSERT_INT_EQ(wcscmp(text, expected[i]), 0);
	}
	ASSERT_BOOL_EQ(
		windowProcedure(
			window,
			WM_COMMAND,
			MAKEWPARAM(0, BN_CLICKED),
			(LPARAM)state->playerButtons[1][PLAYER_HAPPINESS]
		) == 0,
		true
	);
	ASSERT_BOOL_EQ(state->data->teams[1].players[0].morale.value == 20, true);
	ASSERT_BOOL_EQ(state->data->teams[1].players[1].morale.value == 12, true);
	firstLine(state->metadata, L"Viewing fixture: temp-fixture.json (unsaved player edits)");
	changeTab(window, state, 1);
	changeTab(window, state, 0);
	ASSERT_BOOL_EQ(ListView_GetItemState(state->lists[0], 0, LVIS_SELECTED), true);
	NMLISTVIEW deselected = {.hdr = {.hwndFrom = state->lists[1], .code = (UINT)LVN_ITEMCHANGED},
		.iItem = FIXTURE_SLOTS,
		.uChanged = LVIF_STATE,
		.uOldState = LVIS_SELECTED,
		.lParam = 1};
	ListView_SetItemState(state->lists[1], FIXTURE_SLOTS, 0, LVIS_SELECTED);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&deselected) == 0, true);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[1][0]), false);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[0][0]), true);
	ListView_SetItemState(state->lists[0], -1, 0, LVIS_SELECTED);
	NMLISTVIEW all = {.hdr = {.hwndFrom = state->lists[0], .code = (UINT)LVN_ITEMCHANGED},
		.iItem = -1,
		.uChanged = LVIF_STATE,
		.uOldState = LVIS_SELECTED};
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&all) == 0, true);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[0][0]), false);
	ListView_SetItemState(state->lists[0], -1, LVIS_SELECTED, LVIS_SELECTED);
	all.uOldState = 0;
	all.uNewState = LVIS_SELECTED;
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&all) == 0, true);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[0][0]), true);
	ASSERT_BOOL_EQ(state->selectedPlayers[0][1], false);
	state->fileThread = GetCurrentThread();
	enablePlayers(state);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->lists[0]), false);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[0][0]), false);
	state->fileThread = NULL;
	enablePlayers(state);
	ASSERT_BOOL_EQ(IsWindowEnabled(state->playerButtons[0][0]), true);
	discardAnswer = IDNO;
	ASSERT_BOOL_EQ(closeBlocked(window, state), true);
	discardAnswer = IDYES;
	ASSERT_BOOL_EQ(closeBlocked(window, state), false);
	discardAnswer = IDNO;
	*state->data = *original;
	free(original);
	memset(&state->playerEdits, 0, sizeof state->playerEdits);
	memset(state->selectedPlayers, 0, sizeof state->selectedPlayers);
	ASSERT_BOOL_EQ(setMetadata(state) && fillList(state, 0) && fillList(state, 1), true);
}

static void checkSimulationForm(FixtureData *data, const wchar_t *path) {
	INITCOMMONCONTROLSEX controls = {.dwSize = sizeof controls,
		.dwICC = ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_UPDOWN_CLASS | ICC_PROGRESS_CLASS};
	ASSERT_BOOL_EQ(InitCommonControlsEx(&controls), true);
	HINSTANCE instance = GetModuleHandleW(NULL);
	WNDCLASSW definition = {.lpfnWndProc = pitchProcedure,
		.hInstance = instance,
		.cbWndExtra = sizeof(HFONT),
		.lpszClassName = pitchClass};
	ASSERT_BOOL_EQ(RegisterClassW(&definition), true);
	HWND window =
		CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 900, 600, NULL, NULL, instance, NULL);
	ASSERT_BOOL_EQ(window != NULL, true);
	WindowState state = {.data = data, .path = path, .filename = L"temp-fixture.json", .dpi = 96};
	SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)&state);
	ASSERT_BOOL_EQ(createControls(window, &state), true);
	checkMainTabs(window, &state);
	checkTrainingForm(window, &state);
	checkNotes(state.metadata);
	layout(window, &state);
	for (unsigned side = 0; side < 2; ++side) {
		RECT heading = controlBounds(window, state.headings[side]);
		RECT pitch = controlBounds(window, state.pitches[side]);
		RECT list = controlBounds(window, state.lists[side]);
		ASSERT_INT_EQ(pitch.top, heading.bottom);
		ASSERT_INT_EQ(list.top, heading.bottom);
	}
	checkFonts(window, &state);
	checkPlayerControls(window, &state);
	checkVenueForm(window, &state);
	static const wchar_t *const fileLabels[] = {L"Open...", L"Save"};
	for (unsigned i = 0; i < 2; ++i) {
		wchar_t label[16] = {0};
		ASSERT_BOOL_EQ(GetWindowTextW(state.fileButtons[i], label, 16) > 0, true);
		ASSERT_INT_EQ(wcscmp(label, fileLabels[i]), 0);
		ASSERT_BOOL_EQ(GetWindowLongW(state.fileButtons[i], GWL_STYLE) & WS_TABSTOP, true);
		ASSERT_BOOL_EQ(IsWindowEnabled(state.fileButtons[i]), true);
	}
	state.taskbarCreated = RegisterWindowMessageW(L"TaskbarButtonCreated");
	ASSERT_BOOL_EQ(state.taskbarCreated != 0 && state.taskbar == NULL && taskbarCreates == 0, true);
	ASSERT_BOOL_EQ(TabCtrl_GetItemCount(state.tabs) == 3, true);
	wchar_t text[256] = {0};
	TCITEMW tab = {.mask = TCIF_TEXT, .pszText = text, .cchTextMax = 256};
	ASSERT_BOOL_EQ(SendMessageW(state.tabs, TCM_GETITEMW, 0, (LPARAM)&tab), true);
	ASSERT_INT_EQ(wcscmp(text, L"Squads"), 0);
	ASSERT_BOOL_EQ(SendMessageW(state.tabs, TCM_GETITEMW, 1, (LPARAM)&tab), true);
	ASSERT_INT_EQ(wcscmp(text, L"Venue"), 0);
	ASSERT_BOOL_EQ(SendMessageW(state.tabs, TCM_GETITEMW, 2, (LPARAM)&tab), true);
	ASSERT_INT_EQ(wcscmp(text, L"Simulation"), 0);
	int minimum = 0;
	int maximum = 0;
	SendMessageW(state.simulation[SIM_SPINNER], UDM_GETRANGE32, (WPARAM)&minimum, (LPARAM)&maximum);
	ASSERT_BOOL_EQ(minimum == 1 && maximum == 7, true);
	ASSERT_BOOL_EQ(GetWindowTextW(state.simulation[SIM_THREADS], text, 256) == 1, true);
	ASSERT_INT_EQ(wcscmp(text, L"7"), 0);
	ASSERT_BOOL_EQ(GetWindowTextW(state.simulation[SIM_SEEDS_LABEL], text, 256) > 0, true);
	ASSERT_INT_EQ(wcscmp(text, L"Seed pattern (optional):"), 0);
	ASSERT_BOOL_EQ(GetWindowTextW(state.simulation[SIM_SEEDS], text, 256) == 0, true);
	ASSERT_INT_EQ(wcscmp(text, L""), 0);
	ASSERT_BOOL_EQ(
		SendMessageW(state.simulation[SIM_DETAILED], BM_GETCHECK, 0, 0) == BST_UNCHECKED, true
	);
	ASSERT_BOOL_EQ(
		SendMessageW(state.simulation[SIM_KEEP_BUILD], BM_GETCHECK, 0, 0) == BST_CHECKED, true
	);
	ASSERT_BOOL_EQ(GetWindowTextW(state.simulation[SIM_KEEP_BUILD], text, 256) > 0, true);
	ASSERT_INT_EQ(wcscmp(text, L"Skip rebuild"), 0);
	ASSERT_BOOL_EQ(GetWindowLongW(state.simulation[SIM_KEEP_BUILD], GWL_STYLE) & WS_TABSTOP, true);
	ASSERT_BOOL_EQ(SendMessageW(state.simulation[SIM_SEEDS], EM_GETLIMITTEXT, 0, 0) == 255, true);
	ASSERT_BOOL_EQ(GetWindowTextLengthW(state.simulation[SIM_SUMMARY]) == 0, true);
	ASSERT_BOOL_EQ(!controlVisible(state.progress), true);
	ASSERT_BOOL_EQ(GetWindowLongW(state.tabs, GWL_STYLE) & WS_CLIPSIBLINGS, true);
	checkControlColors(window, state.headings[0], WM_CTLCOLORSTATIC);
	checkControlColors(window, state.simulation[SIM_THREADS_LABEL], WM_CTLCOLORSTATIC);
	checkControlColors(window, state.simulation[SIM_DETAILED], WM_CTLCOLORBTN);
	changeTab(window, &state, 0);
	changeTab(window, &state, 1);
	changeTab(window, &state, 2);
	minimumSize(window);
	layout(window, &state);
	checkPageLayout(window, &state);
	state.dpi = 144;
	ASSERT_BOOL_EQ(
		SetWindowPos(
			window, NULL, 0, 0, 1350, 900, SWP_NOMOVE | SWP_NOZORDER | SWP_NOSENDCHANGING
		),
		true
	);
	ASSERT_BOOL_EQ(setFonts(&state), true);
	layout(window, &state);
	checkPageLayout(window, &state);
	state.dpi = 96;
	minimumSize(window);
	ASSERT_BOOL_EQ(setFonts(&state), true);
	layout(window, &state);

	int errors = errorMessages;
	static const wchar_t *const invalidThreads[] = {L"", L"0", L"8", L"-1", L"abc", L"4294967296"};
	for (unsigned i = 0; i < sizeof invalidThreads / sizeof invalidThreads[0]; ++i) {
		ASSERT_BOOL_EQ(SetWindowTextW(state.simulation[SIM_THREADS], invalidThreads[i]), true);
		clickSimulate(window, &state);
		ASSERT_BOOL_EQ(state.simulationThread == NULL && errorMessages == ++errors, true);
	}
	ASSERT_BOOL_EQ(SetWindowTextW(state.simulation[SIM_THREADS], L"2"), true);
	static const wchar_t *const invalidSeeds[] = {L"abc", L"1\nthreads=7", L"1;2"};
	for (unsigned i = 0; i < sizeof invalidSeeds / sizeof invalidSeeds[0]; ++i) {
		ASSERT_BOOL_EQ(SetWindowTextW(state.simulation[SIM_SEEDS], invalidSeeds[i]), true);
		clickSimulate(window, &state);
		ASSERT_BOOL_EQ(state.simulationThread == NULL && errorMessages == ++errors, true);
	}
	ASSERT_BOOL_EQ(simulationCalls == 0, true);
	simulationRelease = CreateEventW(NULL, TRUE, FALSE, NULL);
	ASSERT_BOOL_EQ(simulationRelease != NULL, true);
	expectedProgressWindow = window;
	static const wchar_t *const patterns[] = {
		L"1", L"42", L"1-1000", L"1,3,5", L"1,4,7-70", L"keep", L""};
	for (unsigned i = 0; i < sizeof patterns / sizeof patterns[0]; ++i) {
		if (i == 4) {
			wcscpy(state.savedFilename, L"saved fixture.json");
		}
		ASSERT_BOOL_EQ(
			paths_absolute(
				state.savedFilename[0] ? state.savedFilename : path, expectedInput, HARNESS_PATH_LENGTH
			),
			true
		);
		expectedSeeds = patterns[i][0] ? patterns[i] : L"keep";
		expectedThreads = i % 2 ? L"7" : L"1";
		expectedDetailed = i % 2 != 0;
		expectedKeepBuild = i % 3 != 1;
		simulationResult = i == 5 ? 1 : 0;
		ASSERT_BOOL_EQ(SetWindowTextW(state.simulation[SIM_SEEDS], patterns[i]), true);
		ASSERT_BOOL_EQ(SetWindowTextW(state.simulation[SIM_THREADS], expectedThreads), true);
		SendMessageW(
			state.simulation[SIM_DETAILED], BM_SETCHECK, expectedDetailed ? BST_CHECKED : BST_UNCHECKED, 0
		);
		SendMessageW(
			state.simulation[SIM_KEEP_BUILD],
			BM_SETCHECK,
			expectedKeepBuild ? BST_CHECKED : BST_UNCHECKED,
			0
		);
		ASSERT_BOOL_EQ(ResetEvent(simulationRelease), true);
		clickSimulate(window, &state);
		ASSERT_BOOL_EQ(state.simulationThread != NULL, true);
		checkSimulationSummary(&state, L"n = 0: home 0 (0.0%) / draw 0 (0.0%) / away 0 (0.0%)");
		if (i == 0) {
			ASSERT_BOOL_EQ(taskbarStateCalls == 0 && state.taskbar == NULL, true);
			ASSERT_BOOL_EQ(windowProcedure(window, state.taskbarCreated, 0, 0) == 0, true);
		}
		ASSERT_BOOL_EQ(state.taskbar != NULL && taskbarState == TBPF_INDETERMINATE, true);
		HANDLE worker = state.simulationThread;
		ASSERT_BOOL_EQ(controlVisible(state.progress), true);
		ASSERT_BOOL_EQ(SendMessageW(state.progress, PBM_GETPOS, 0, 0) == 0, true);
		checkPageLayout(window, &state);
		simulationProgress(window, 0, 1000, 0, 0);
		ASSERT_BOOL_EQ(SendMessageW(state.progress, PBM_GETRANGE, FALSE, 0) == 1000, true);
		ASSERT_BOOL_EQ(
			taskbarState == TBPF_NORMAL && taskbarCompleted == 0 && taskbarTotal == 1000, true
		);
		checkSimulationSummary(&state, L"n = 0: home 0 (0.0%) / draw 0 (0.0%) / away 0 (0.0%)");
		simulationProgress(window, 1, 1000, 1, 0);
		checkSimulationSummary(&state, L"n = 1: home 1 (100.0%) / draw 0 (0.0%) / away 0 (0.0%)");
		simulationProgress(window, 2, 1000, 1, 1);
		checkSimulationSummary(&state, L"n = 2: home 1 (50.0%) / draw 1 (50.0%) / away 0 (0.0%)");
		simulationProgress(window, 3, 1000, 1, 1);
		checkSimulationSummary(&state, L"n = 3: home 1 (33.3%) / draw 1 (33.3%) / away 1 (33.3%)");
		simulationProgress(window, 250, 1000, 100, 50);
		ASSERT_BOOL_EQ(SendMessageW(state.progress, PBM_GETPOS, 0, 0) == 250, true);
		ASSERT_BOOL_EQ(
			taskbarState == TBPF_NORMAL && taskbarCompleted == 250 && taskbarTotal == 1000, true
		);
		checkSimulationSummary(
			&state, L"n = 250: home 100 (40.0%) / draw 50 (20.0%) / away 100 (40.0%)"
		);
		unsigned stateCalls = taskbarStateCalls;
		unsigned valueCalls = taskbarValueCalls;
		ASSERT_BOOL_EQ(windowProcedure(window, HARNESS_PROGRESS_MESSAGE, 1001, 1000) == 0, true);
		ASSERT_BOOL_EQ(windowProcedure(window, HARNESS_PROGRESS_MESSAGE, 0, 0) == 0, true);
		ASSERT_BOOL_EQ(windowProcedure(window, HARNESS_PROGRESS_MESSAGE, 0, -1) == 0, true);
		ASSERT_BOOL_EQ(
			windowProcedure(window, HARNESS_PROGRESS_MESSAGE, 0, (LPARAM)INT_MAX + 1) == 0, true
		);
		simulationProgress(window, 250, 1000, 251, 0);
		simulationProgress(window, 250, 1000, 100, 151);
		ASSERT_BOOL_EQ(SendMessageW(state.progress, PBM_GETPOS, 0, 0) == 250, true);
		ASSERT_BOOL_EQ(taskbarStateCalls == stateCalls && taskbarValueCalls == valueCalls, true);
		checkSimulationSummary(
			&state, L"n = 250: home 100 (40.0%) / draw 50 (20.0%) / away 100 (40.0%)"
		);
		unsigned creates = taskbarCreates;
		unsigned releases = taskbarReleases;
		ASSERT_BOOL_EQ(windowProcedure(window, state.taskbarCreated, 0, 0) == 0, true);
		ASSERT_BOOL_EQ(taskbarCreates == creates + 1 && taskbarReleases == releases + 1, true);
		ASSERT_BOOL_EQ(taskbarInitializations == taskbarCreates, true);
		ASSERT_BOOL_EQ(
			taskbarState == TBPF_NORMAL && taskbarCompleted == 250 && taskbarTotal == 1000, true
		);
		if (i == 0) {
			taskbarValueResult = E_FAIL;
			simulationProgress(window, 500, 1000, 200, 100);
			ASSERT_BOOL_EQ(state.taskbar == NULL && state.simulationThread == worker, true);
			ASSERT_BOOL_EQ(SendMessageW(state.progress, PBM_GETPOS, 0, 0) == 500, true);
			checkSimulationSummary(
				&state, L"n = 500: home 200 (40.0%) / draw 100 (20.0%) / away 200 (40.0%)"
			);
			taskbarValueResult = S_OK;
			ASSERT_BOOL_EQ(windowProcedure(window, state.taskbarCreated, 0, 0) == 0, true);
			ASSERT_BOOL_EQ(taskbarCompleted == 500 && taskbarTotal == 1000, true);
		}
		ASSERT_BOOL_EQ(!IsWindowEnabled(state.simulation[SIM_SUBMIT]), true);
		ASSERT_BOOL_EQ(WaitForSingleObject(worker, 0) == WAIT_TIMEOUT, true);
		clickSimulate(window, &state);
		ASSERT_BOOL_EQ(state.simulationThread == worker, true);
		ASSERT_BOOL_EQ(windowProcedure(window, WM_CLOSE, 0, 0) == 0, true);
		ASSERT_BOOL_EQ(IsWindow(window) && errorMessages == ++errors, true);
		changeTab(window, &state, 0);
		ASSERT_BOOL_EQ(controlVisible(state.progress), true);
		changeTab(window, &state, 2);
		ASSERT_BOOL_EQ(controlVisible(state.progress), true);
		changeMainTab(window, &state, 1);
		simulationProgress(window, 500, 1000, 200, 100);
		ASSERT_BOOL_EQ(controlVisible(state.progress), false);
		changeMainTab(window, &state, 0);
		ASSERT_BOOL_EQ(controlVisible(state.progress), true);
		ASSERT_BOOL_EQ(SetWindowPos(window, NULL, 0, 0, 1000, 700, SWP_NOMOVE | SWP_NOZORDER), true);
		layout(window, &state);
		checkPageLayout(window, &state);
		simulationProgress(window, 750, 1000, 375, 125);
		checkSimulationSummary(
			&state, L"n = 750: home 375 (50.0%) / draw 125 (16.7%) / away 250 (33.3%)"
		);
		if (!simulationResult) {
			ASSERT_BOOL_EQ(
				PostMessageW(
					window,
					HARNESS_PROGRESS_MESSAGE,
					(WPARAM)(UINT64_C(500) << 32 | 1000),
					(LPARAM)(UINT64_C(250) << 32 | 1000)
				),
				true
			);
		}
		ASSERT_BOOL_EQ(SetEvent(simulationRelease), true);
		ASSERT_BOOL_EQ(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0, true);
		changeMainTab(window, &state, 1);
		ASSERT_BOOL_EQ(windowProcedure(window, WM_TIMER, SIMULATION_TIMER, 0) == 0, true);
		checkTrainingVisible(window, &state);
		changeMainTab(window, &state, 0);
		ASSERT_BOOL_EQ(state.simulationThread == NULL, true);
		ASSERT_BOOL_EQ(taskbarState == TBPF_NOPROGRESS, true);
		ASSERT_BOOL_EQ(!controlVisible(state.progress), true);
		checkSimulationSummary(
			&state,
			simulationResult ? L"n = 750: home 375 (50.0%) / draw 125 (16.7%) / away 250 (33.3%)"
											 : L"n = 1000: home 500 (50.0%) / draw 250 (25.0%) / away 250 (25.0%)"
		);
		checkPageLayout(window, &state);
		stateCalls = taskbarStateCalls;
		valueCalls = taskbarValueCalls;
		ASSERT_BOOL_EQ(windowProcedure(window, HARNESS_PROGRESS_MESSAGE, 1, 10) == 0, true);
		ASSERT_BOOL_EQ(
			SendMessageW(state.progress, PBM_GETPOS, 0, 0) == (simulationResult ? 750 : 1000), true
		);
		ASSERT_BOOL_EQ(taskbarStateCalls == stateCalls && taskbarValueCalls == valueCalls, true);
		changeTab(window, &state, 0);
		changeTab(window, &state, 2);
		checkSimulationSummary(
			&state,
			simulationResult ? L"n = 750: home 375 (50.0%) / draw 125 (16.7%) / away 250 (33.3%)"
											 : L"n = 1000: home 500 (50.0%) / draw 250 (25.0%) / away 250 (25.0%)"
		);
		ASSERT_BOOL_EQ(IsWindowEnabled(state.simulation[SIM_SUBMIT]), true);
		ASSERT_BOOL_EQ(simulationCalls == i + 1, true);
		ASSERT_BOOL_EQ(GetWindowTextW(state.simulation[SIM_STATUS], text, 256) > 0, true);
		ASSERT_BOOL_EQ(wcsstr(text, simulationResult ? L"failed" : L"complete") != NULL, true);
		if (simulationResult) {
			++errors;
		}
		ASSERT_BOOL_EQ(errorMessages == errors, true);
		ASSERT_BOOL_EQ(
			GetWindowTextW(state.simulation[SIM_SEEDS], text, 256) == (int)wcslen(patterns[i]), true
		);
		ASSERT_INT_EQ(wcscmp(text, patterns[i]), 0);
	}
	taskbarCreateResult = E_FAIL;
	ASSERT_BOOL_EQ(windowProcedure(window, state.taskbarCreated, 0, 0) == 0, true);
	ASSERT_BOOL_EQ(state.taskbar == NULL, true);
	taskbarCreateResult = S_OK;
	taskbarInitResult = E_FAIL;
	ASSERT_BOOL_EQ(windowProcedure(window, state.taskbarCreated, 0, 0) == 0, true);
	ASSERT_BOOL_EQ(state.taskbar == NULL, true);
	taskbarInitResult = S_OK;
	taskbarStateResult = E_FAIL;
	ASSERT_BOOL_EQ(windowProcedure(window, state.taskbarCreated, 0, 0) == 0, true);
	ASSERT_BOOL_EQ(state.taskbar == NULL, true);
	taskbarStateResult = S_OK;
	checkTeamEditor(window, &state, 1);
	checkTeamEditor(window, &state, 0);
	checkPlayerSwap(window, &state);
	static const char venueFixture[] = "{\"format\":\"fm24-match-config/1\",\"fields\":["
																		 "{\"name\":\"venue.pitch.width\",\"u32\":1116156723},"
																		 "{\"name\":\"venue.pitch.half_width\",\"u32\":0}]}";
	wchar_t venuePath[HARNESS_PATH_LENGTH];
	ASSERT_BOOL_EQ(paths_absolute(L"venue-simulation.json", venuePath, HARNESS_PATH_LENGTH), true);
	ASSERT_BOOL_EQ(files_write(venuePath, venueFixture, sizeof venueFixture - 1), true);
	SimulationJob venueJob = {.progressWindow = (uintptr_t)window};
	wcscpy(venueJob.input, venuePath);
	wcscpy(venueJob.seeds, L"keep");
	wcscpy(venueJob.threads, L"1");
	venueJob.venueValues[VENUE_WIDTH] =
		(FixtureNumber){.value = fixtureData_fromFloat(72.5f), .known = true};
	wcscpy(expectedInput, venuePath);
	expectedSeeds = L"keep";
	expectedThreads = L"1";
	expectedDetailed = false;
	expectedKeepBuild = false; // this job is built directly, without the form
	expectedVenueInput = true;
	simulationResult = 0;
	ASSERT_BOOL_EQ(SetEvent(simulationRelease), true);
	ASSERT_INT_EQ((int)simulateFixture(&venueJob), 0);
	ASSERT_BOOL_EQ(fileMissing(simulationTemporary), true);
	checkContents(venuePath, venueFixture);
	expectedVenueInput = false;
	ByteBuffer squad = {0};
	fixtureTest_config(&squad);
	ASSERT_BOOL_EQ(files_write(venuePath, squad.data, squad.length), true);
	memset(venueJob.venueValues, 0, sizeof venueJob.venueValues);
	venueJob.playerEdits.players[0][0] = FIXTURE_MAX_HAPPINESS;
	venueJob.playerEdits.players[1][11] = FIXTURE_MAX_CONDITION;
	expectedPlayerInput = true;
	ASSERT_INT_EQ((int)simulateFixture(&venueJob), 0);
	ASSERT_BOOL_EQ(fileMissing(simulationTemporary), true);
	checkContents(venuePath, buffer_string(&squad));
	expectedPlayerInput = false;
	buffer_free(&squad);
	expectedKeepBuild = true;
	ASSERT_BOOL_EQ(DeleteFileW(venuePath), true);
	ASSERT_BOOL_EQ(windowProcedure(window, state.taskbarCreated, 0, 0) == 0, true);
	ASSERT_BOOL_EQ(state.taskbar != NULL && taskbarState == TBPF_NOPROGRESS, true);
	releaseTaskbar(&state);
	ASSERT_BOOL_EQ(state.taskbar == NULL && taskbarReleases == taskbarInitializations, true);
	ASSERT_BOOL_EQ(CloseHandle(simulationRelease), true);
	ASSERT_BOOL_EQ(state.editIcon != NULL, true);
	HBITMAP cached = state.editIcon;
	ASSERT_BOOL_EQ(windowProcedure(window, WM_DESTROY, 0, 0) == 0, true);
	ASSERT_BOOL_EQ(state.editIcon == NULL, true);
	BITMAP image;
	ASSERT_INT_EQ(GetObjectW(cached, sizeof image, &image), 0);
	// WM_QUIT is only retrieved once no other posted messages are queued, and the system posts
	// some of its own (e.g. WM_DWMNCRENDERINGCHANGED) to the test's windows, so drain those first.
	MSG quit = {0};
	while (PeekMessageW(&quit, NULL, 0, 0, PM_REMOVE) && quit.message != WM_QUIT) {
	}
	ASSERT_BOOL_EQ(quit.message == WM_QUIT, true);
	ASSERT_BOOL_EQ(DestroyWindow(window), true);
	ASSERT_BOOL_EQ(DeleteObject(state.font), true);
	ASSERT_BOOL_EQ(DeleteObject(state.headingFont), true);
	ASSERT_BOOL_EQ(DeleteObject(state.columnHeadingFont), true);
	ASSERT_BOOL_EQ(UnregisterClassW(pitchClass, instance), true);

	static const unsigned long limits[] = {1, HARNESS_MAX_THREADS};
	for (unsigned i = 0; i < sizeof limits / sizeof limits[0]; ++i) {
		threadLimit = limits[i];
		window =
			CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 900, 600, NULL, NULL, instance, NULL);
		ASSERT_BOOL_EQ(window != NULL, true);
		state = (WindowState){0};
		ASSERT_BOOL_EQ(createSimulationControls(window, &state), true);
		SendMessageW(state.simulation[SIM_SPINNER], UDM_GETRANGE32, (WPARAM)&minimum, (LPARAM)&maximum);
		ASSERT_BOOL_EQ(minimum == 1 && maximum == (int)threadLimit, true);
		ASSERT_BOOL_EQ(
			SendMessageW(state.simulation[SIM_SPINNER], UDM_GETPOS32, 0, 0) == (LRESULT)threadLimit, true
		);
		ASSERT_BOOL_EQ(DestroyWindow(window), true);
	}
}

static void clickFile(HWND window, WindowState *state, bool save) {
	dialogSave = save;
	ASSERT_BOOL_EQ(
		windowProcedure(
			window,
			WM_COMMAND,
			MAKEWPARAM(0, BN_CLICKED),
			(LPARAM)state->fileButtons[save ? FILE_SAVE_BUTTON : FILE_OPEN_BUTTON]
		) == 0,
		true
	);
}

static void finishFile(HWND window, WindowState *state) {
	ASSERT_BOOL_EQ(state->fileThread != NULL, true);
	if (!state->fileThread) {
		return;
	}
	ASSERT_BOOL_EQ(SetEvent(fileRelease), true);
	ASSERT_BOOL_EQ(WaitForSingleObject(state->fileThread, 5000) == WAIT_OBJECT_0, true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_TIMER, FILE_TIMER, 0) == 0, true);
	ASSERT_BOOL_EQ(state->fileThread == NULL && state->fileJob.data == NULL, true);
	ASSERT_BOOL_EQ(ResetEvent(fileRelease), true);
	for (unsigned i = 0; i < FILE_CONTROL_COUNT; ++i) {
		ASSERT_BOOL_EQ(IsWindowEnabled(state->fileButtons[i]), true);
	}
}

static void checkFileOperations(FixtureData *data) {
	HINSTANCE instance = GetModuleHandleW(NULL);
	WNDCLASSW definition = {.lpfnWndProc = pitchProcedure,
		.hInstance = instance,
		.cbWndExtra = sizeof(HFONT),
		.lpszClassName = pitchClass};
	ASSERT_BOOL_EQ(RegisterClassW(&definition), true);
	HWND window =
		CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 900, 600, NULL, NULL, instance, NULL);
	ASSERT_BOOL_EQ(window != NULL, true);
	wchar_t source[HARNESS_PATH_LENGTH];
	wchar_t json[HARNESS_PATH_LENGTH];
	wchar_t binary[HARNESS_PATH_LENGTH];
	ASSERT_BOOL_EQ(paths_absolute(L"source.json", source, HARNESS_PATH_LENGTH), true);
	ASSERT_BOOL_EQ(paths_absolute(L"saved fixture.json", json, HARNESS_PATH_LENGTH), true);
	ASSERT_BOOL_EQ(paths_absolute(L"saved fixture.bin", binary, HARNESS_PATH_LENGTH), true);
	ASSERT_BOOL_EQ(files_write(source, "{\"fixture\":true}", 16), true);
	WindowState state = {
		.data = data, .path = source, .filename = L"source.json", .dpi = 96, .metadataHeight = 110};
	SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)&state);
	ASSERT_BOOL_EQ(createControls(window, &state), true);
	activeWindow = window;
	dialogOwner = window;
	fileRelease = CreateEventW(NULL, TRUE, FALSE, NULL);
	ASSERT_BOOL_EQ(fileRelease != NULL, true);
	int errors = errorMessages;
	unsigned creates = dialogCreates;
	unsigned releases = dialogReleases;
	unsigned shells = shellReleases;
	unsigned discards = discardPrompts;

	// Cancelling and setup failures must leave the current source untouched.
	dialogShowResult = HRESULT_FROM_WIN32(ERROR_CANCELLED);
	clickFile(window, &state, false);
	ASSERT_BOOL_EQ(state.fileThread == NULL && state.path == source && errorMessages == errors, true);
	ASSERT_BOOL_EQ(dialogCreates == creates + 1 && dialogReleases == releases + 1, true);
	ASSERT_BOOL_EQ(shellReleases == shells + 1, true);
	dialogCreateResult = E_FAIL;
	clickFile(window, &state, false);
	ASSERT_BOOL_EQ(
		state.fileThread == NULL && state.path == source && errorMessages == ++errors, true
	);
	dialogCreateResult = S_OK;
	dialogShowResult = S_OK;
	dialogPath = L"C:\\unsupported.txt";
	clickFile(window, &state, false);
	ASSERT_BOOL_EQ(state.fileThread == NULL && errorMessages == ++errors, true);

	state.temporary = true;
	ASSERT_BOOL_EQ(setMetadata(&state), true);
	dialogPath = source;
	fileLoadPath = source;
	discardAnswer = IDNO;
	clickFile(window, &state, false);
	ASSERT_BOOL_EQ(
		state.fileThread == NULL && state.temporary && discardPrompts == discards + 1, true
	);
	discardAnswer = IDYES;
	fileFailure = true;
	clickFile(window, &state, false);
	ASSERT_BOOL_EQ(state.fileThread != NULL && discardPrompts == discards + 2, true);
	ASSERT_BOOL_EQ(state.path == source && state.temporary, true);
	for (unsigned i = 0; i < FILE_CONTROL_COUNT; ++i) {
		ASSERT_BOOL_EQ(!IsWindowEnabled(state.fileButtons[i]), true);
	}
	ASSERT_BOOL_EQ(!IsWindowEnabled(state.simulation[SIM_SUBMIT]), true);
	clickSimulate(window, &state);
	ASSERT_BOOL_EQ(state.simulationThread == NULL, true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_CLOSE, 0, 0) == 0, true);
	ASSERT_BOOL_EQ(IsWindow(window) && errorMessages == ++errors, true);
	finishFile(window, &state);
	ASSERT_BOOL_EQ(state.path == source && state.temporary && errorMessages == ++errors, true);
	firstLine(state.metadata, L"This fixture object is not saved. Click here to export it");

	fileFailure = false;
	SetWindowTextW(state.simulation[SIM_SUMMARY], L"Old result");
	clickFile(window, &state, false);
	finishFile(window, &state);
	ASSERT_BOOL_EQ(!state.temporary && !state.missing && errorMessages == errors, true);
	ASSERT_INT_EQ(wcscmp(state.savedFilename, source), 0);
	ASSERT_INT_EQ(wcscmp(state.filename, L"source.json"), 0);
	ASSERT_INT_EQ(strcmp(state.data->teams[0].name, "Opened home"), 0);
	ASSERT_INT_EQ(strcmp(state.data->teams[1].name, "Opened away"), 0);
	ASSERT_INT_EQ(GetWindowTextLengthW(state.simulation[SIM_SUMMARY]), 0);
	ASSERT_BOOL_EQ(discardPrompts == discards + 3 && fileLoads == 2, true);

	dialogFilename = L"source.json";
	dialogPath = json;
	dialogShowResult = HRESULT_FROM_WIN32(ERROR_CANCELLED);
	clickFile(window, &state, true);
	ASSERT_BOOL_EQ(state.fileThread == NULL && wcscmp(state.savedFilename, source) == 0, true);
	dialogShowResult = S_OK;
	fileSaveInput = source;
	fileSaveOutput = json;
	fileFailure = true;
	clickFile(window, &state, true);
	finishFile(window, &state);
	ASSERT_BOOL_EQ(wcscmp(state.savedFilename, source) == 0 && errorMessages == ++errors, true);
	ASSERT_BOOL_EQ(fileMissing(json), true);

	fileFailure = false;
	// A successful save of an edited temporary fixture must survive temporary-file cleanup.
	wcscpy(state.replacementPath, source);
	state.path = state.replacementPath;
	state.savedFilename[0] = 0;
	state.temporary = true;
	dialogFilename = L"source.json";
	clickFile(window, &state, true);
	finishFile(window, &state);
	ASSERT_BOOL_EQ(!state.temporary && !state.missing && state.replacementPath[0] == 0, true);
	ASSERT_BOOL_EQ(fileMissing(source), true);
	ASSERT_INT_EQ(wcscmp(state.savedFilename, json), 0);
	ASSERT_INT_EQ(wcscmp(state.filename, L"saved fixture.json"), 0);
	checkContents(json, "{\"fixture\":true}");

	dialogFilename = L"saved fixture.json";
	dialogPath = binary;
	fileSaveInput = json;
	fileSaveOutput = binary;
	clickFile(window, &state, true);
	finishFile(window, &state);
	ASSERT_INT_EQ(wcscmp(state.savedFilename, binary), 0);
	checkContents(binary, "{\"fixture\":true}");

	// The active binary source determines the default save format and the next open's load path.
	dialogBinary = true;
	dialogFilename = L"saved fixture.bin";
	dialogPath = json;
	fileSaveInput = binary;
	fileSaveOutput = json;
	clickFile(window, &state, true);
	finishFile(window, &state);
	ASSERT_INT_EQ(wcscmp(state.savedFilename, json), 0);
	dialogBinary = false;
	dialogPath = binary;
	fileLoadPath = binary;
	clickFile(window, &state, false);
	finishFile(window, &state);
	ASSERT_INT_EQ(wcscmp(state.savedFilename, binary), 0);
	ASSERT_BOOL_EQ(fileLoads == 3 && fileSaves == 4 && errorMessages == errors, true);
	ASSERT_BOOL_EQ(discardPrompts == discards + 3, true);
	wcscpy(state.replacementPath, binary);
	setActivePath(&state, binary, false);
	ASSERT_BOOL_EQ(state.replacementPath[0] == 0 && !fileMissing(binary), true);

	// Team edits still work after a binary Save As becomes the active source.
	fileLoadPath = NULL;
	fileSaveInput = binary;
	binaryReplacement = true;
	replacementResult = 0;
	replacementLoadFailure = false;
	replacementRelease = CreateEventW(NULL, TRUE, TRUE, NULL);
	ASSERT_BOOL_EQ(replacementRelease != NULL, true);
	for (unsigned side = 0; side < 2; ++side) {
		expectedSide = side;
		expectedTeam = side ? L"Luton Town" : L"Norwich City";
		ReplaceTeamJob replacement = {.side = side};
		wcscpy(replacement.input, binary);
		wcscpy(replacement.team, expectedTeam);
		replacement.data = calloc(1, sizeof *replacement.data);
		ASSERT_BOOL_EQ(replacement.data != NULL, true);
		if (replacement.data) {
			ASSERT_INT_EQ((int)replaceTeam(&replacement), 0);
			ASSERT_INT_EQ(
				strcmp(replacement.data->teams[side].name, side ? "Luton Town" : "Norwich City"), 0
			);
		}
		free(replacement.data);
		removeReplacement(replacement.output);
	}
	ASSERT_BOOL_EQ(CloseHandle(replacementRelease), true);
	binaryReplacement = false;

	wchar_t directory[HARNESS_PATH_LENGTH];
	wchar_t expectedDirectory[HARNESS_PATH_LENGTH];
	wcscpy(expectedDirectory, json);
	*wcsrchr(expectedDirectory, L'\\') = 0;
	ASSERT_BOOL_EQ(GetCurrentDirectoryW(HARNESS_PATH_LENGTH, directory) > 0, true);
	ASSERT_INT_EQ(wcscmp(directory, expectedDirectory), 0);
	ASSERT_BOOL_EQ(dialogCreates == dialogReleases + 1, true);
	activeWindow = NULL;
	fileLoadPath = NULL;
	ASSERT_BOOL_EQ(CloseHandle(fileRelease), true);
	ASSERT_BOOL_EQ(DestroyWindow(window), true);
	ASSERT_BOOL_EQ(DeleteObject(state.font), true);
	ASSERT_BOOL_EQ(DeleteObject(state.headingFont), true);
	ASSERT_BOOL_EQ(DeleteObject(state.columnHeadingFont), true);
	ASSERT_BOOL_EQ(UnregisterClassW(pitchClass, instance), true);
	ASSERT_BOOL_EQ(DeleteFileW(json), true);
	ASSERT_BOOL_EQ(DeleteFileW(binary), true);
}

TEST(exports_fixtures_and_runs_simulations) {
	wchar_t original[HARNESS_PATH_LENGTH] = {0};
	wchar_t temporary[HARNESS_PATH_LENGTH] = {0};
	wchar_t directory[HARNESS_PATH_LENGTH] = {0};
	wchar_t outputDirectory[HARNESS_PATH_LENGTH] = {0};
	wchar_t source[HARNESS_PATH_LENGTH] = {0};
	DWORD length = GetCurrentDirectoryW(HARNESS_PATH_LENGTH, original);
	ASSERT_BOOL_EQ(length > 0 && length < HARNESS_PATH_LENGTH, true);
	if (!length || length >= HARNESS_PATH_LENGTH) {
		return;
	}
	length = GetTempPathW(HARNESS_PATH_LENGTH, temporary);
	ASSERT_BOOL_EQ(length > 0 && length < HARNESS_PATH_LENGTH, true);
	if (!length || length >= HARNESS_PATH_LENGTH) {
		return;
	}
	UINT unique = GetTempFileNameW(temporary, L"fme", 0, directory);
	ASSERT_BOOL_EQ(unique != 0, true);
	if (!unique) {
		return;
	}
	ASSERT_BOOL_EQ(DeleteFileW(directory), true);
	BOOL created = CreateDirectoryW(directory, NULL);
	ASSERT_BOOL_EQ(created, true);
	if (!created) {
		return;
	}
	bool joined = paths_join(outputDirectory, HARNESS_PATH_LENGTH, directory, L"exports");
	ASSERT_BOOL_EQ(joined, true);
	if (!joined) {
		goto removeDirectory;
	}
	created = CreateDirectoryW(outputDirectory, NULL);
	ASSERT_BOOL_EQ(created, true);
	if (!created) {
		goto removeDirectory;
	}
	joined = paths_join(source, HARNESS_PATH_LENGTH, directory, L"temp-fixture.json");
	ASSERT_BOOL_EQ(joined, true);
	if (!joined) {
		goto removeOutputDirectory;
	}
	bool written = files_write(source, "{\"fixture\":true}", 16);
	ASSERT_BOOL_EQ(written, true);
	if (!written) {
		goto removeOutputDirectory;
	}
	BOOL changed = SetCurrentDirectoryW(outputDirectory);
	ASSERT_BOOL_EQ(changed, true);
	if (!changed) {
		goto removeSource;
	}
	HMODULE richEdit = LoadLibraryW(L"Msftedit.dll");
	ASSERT_BOOL_EQ(richEdit != NULL, true);
	if (!richEdit) {
		goto restoreDirectory;
	}
	HWND window =
		CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 800, 400, NULL, NULL, NULL, NULL);
	ASSERT_BOOL_EQ(window != NULL, true);
	if (!window) {
		goto freeRichEdit;
	}
	FixtureData *data = calloc(1, sizeof *data);
	ASSERT_BOOL_EQ(data != NULL, true);
	if (!data) {
		goto destroyWindow;
	}
	(void)snprintf(data->teams[0].name, FIXTURE_TEXT, "Aston Villa");
	(void)snprintf(data->teams[1].name, FIXTURE_TEXT, "Bristol City");
	WindowState state = {.data = data, .path = source, .filename = L"temp-fixture.json", .dpi = 96};
	state.metadata = CreateWindowExW(
		0,
		MSFTEDIT_CLASS,
		L"",
		WS_CHILD | ES_MULTILINE | ES_READONLY,
		0,
		0,
		800,
		400,
		window,
		NULL,
		NULL,
		NULL
	);
	ASSERT_BOOL_EQ(state.metadata != NULL, true);
	SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)&state);
	ASSERT_BOOL_EQ(setMetadata(&state), true);
	firstLine(state.metadata, L"Viewing fixture: temp-fixture.json");
	checkFormat(state.metadata, 17, 34, CFE_BOLD, GetSysColor(COLOR_WINDOWTEXT));
	checkNotes(state.metadata);

	state.temporary = true;
	ASSERT_BOOL_EQ(setMetadata(&state), true);
	firstLine(state.metadata, L"This fixture object is not saved. Click here to export it");
	LONG linkStart = (LONG)wcslen(unsavedPrefix);
	LONG linkEnd = linkStart + (LONG)wcslen(exportLink);
	checkFormat(state.metadata, 0, linkStart, CFE_BOLD, RGB(255, 0, 0));
	checkFormat(state.metadata, linkStart, linkEnd, CFE_LINK | CFE_UNDERLINE, RGB_BLUE);
	checkFormat(state.metadata, linkEnd, linkEnd + 13, 0, GetSysColor(COLOR_WINDOWTEXT));
	checkNotes(state.metadata);

	ENLINK link = {.nmhdr = {.hwndFrom = state.metadata, .code = EN_LINK}, .msg = WM_LBUTTONDOWN};
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&link) == 0, true);
	ASSERT_BOOL_EQ(state.temporary, true);
	link.msg = WM_LBUTTONUP;
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&link) == 1, true);
	ASSERT_BOOL_EQ(!state.temporary && !state.missing && errorMessages == 0, true);
	ASSERT_INT_EQ(wcscmp(state.savedFilename, L"aston-villa-v-bristol-city-12345.json"), 0);
	firstLine(state.metadata, L"Viewing fixture: aston-villa-v-bristol-city-12345.json");
	checkContents(state.savedFilename, "{\"fixture\":true}");
	checkContents(source, "{\"fixture\":true}");

	ASSERT_BOOL_EQ(files_write(state.savedFilename, "existing", 8), true);
	state.temporary = true;
	ASSERT_BOOL_EQ(setMetadata(&state), true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&link) == 1, true);
	ASSERT_BOOL_EQ(state.temporary && !state.missing && errorMessages == 1, true);
	firstLine(state.metadata, L"This fixture object is not saved. Click here to export it");
	checkContents(state.savedFilename, "existing");
	ASSERT_BOOL_EQ(DeleteFileW(state.savedFilename), true);

	ASSERT_BOOL_EQ(DeleteFileW(source), true);
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&link) == 1, true);
	ASSERT_BOOL_EQ(state.temporary && state.missing && errorMessages == 1, true);
	firstLine(state.metadata, L"Fixture cannot be found; restart the app");
	checkFormat(state.metadata, 0, (LONG)wcslen(missingFixture), CFE_BOLD, RGB(255, 0, 0));
	ASSERT_BOOL_EQ(setMetadata(&state), true);
	firstLine(state.metadata, L"Fixture cannot be found; restart the app");
	ASSERT_BOOL_EQ(windowProcedure(window, WM_NOTIFY, 0, (LPARAM)&link) == 1, true);
	ASSERT_BOOL_EQ(errorMessages == 1, true);

	checkSimulationForm(data, source);
	checkFileOperations(data);
	free(data);
destroyWindow:
	ASSERT_BOOL_EQ(DestroyWindow(window), true);
freeRichEdit:
	ASSERT_BOOL_EQ(FreeLibrary(richEdit), true);
restoreDirectory:
	ASSERT_BOOL_EQ(SetCurrentDirectoryW(original), true);
removeSource:
	if (!fileMissing(source)) {
		ASSERT_BOOL_EQ(DeleteFileW(source), true);
	}
removeOutputDirectory:
	ASSERT_BOOL_EQ(RemoveDirectoryW(outputDirectory), true);
removeDirectory:
	ASSERT_BOOL_EQ(RemoveDirectoryW(directory), true);
}

void registerFixtureWindowTests(void) {
	test_run(
		"fixture window exports fixtures, replaces opponents and runs simulations",
		test_exports_fixtures_and_runs_simulations
	);
}
