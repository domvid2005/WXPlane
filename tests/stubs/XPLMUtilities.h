#pragma once
#include "XPLMDefs.h"
void XPLMDebugString(const char*);
void XPLMGetPrefsPath(char*);
const char* XPLMGetDirectorySeparator(void);
typedef int XPLMHostApplicationID;
void XPLMGetVersions(int* outXPlaneVersion, int* outXPLMVersion, XPLMHostApplicationID* outHostID);
int XPLMGetDirectoryContents(const char* inDirectoryPath, int inFirstReturn, char* outFileNames, int inFileNameBufSize, char** outIndices, int inIndexCount, int* outTotalFiles, int* outReturnedFiles);
char* XPLMExtractFileAndPath(char*);
typedef void* XPLMCommandRef;
XPLMCommandRef XPLMFindCommand(const char*);
void XPLMCommandOnce(XPLMCommandRef);
enum { xplm_CommandBegin = 0, xplm_CommandContinue = 1, xplm_CommandEnd = 2 };
typedef int XPLMCommandPhase;
typedef int (*XPLMCommandCallback_f)(XPLMCommandRef, XPLMCommandPhase, void*);
XPLMCommandRef XPLMCreateCommand(const char* name, const char* description);
void XPLMRegisterCommandHandler(XPLMCommandRef, XPLMCommandCallback_f, int before, void* refcon);
void XPLMUnregisterCommandHandler(XPLMCommandRef, XPLMCommandCallback_f, int before, void* refcon);
