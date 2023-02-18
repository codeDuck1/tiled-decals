/*
 * Copyright (c) 2017-2022 The Forge Interactive Inc.
 *
 * This file is part of The-Forge
 * (see https://github.com/ConfettiFX/The-Forge).
 *
 * Licensed to the Apache Software Foundation (ASF) under one
 * or more contributor license agreements.  See the NOTICE file
 * distributed with this work for additional information
 * regarding copyright ownership.  The ASF licenses this file
 * to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance
 * with the License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing,
 * software distributed under the License is distributed on an
 * "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
 * KIND, either express or implied.  See the License for the
 * specific language governing permissions and limitations
 * under the License.
*/

#include "../../Application/Config.h"

#include <functional>

#if !defined(XBOX)
#include "shlobj.h"
#include "commdlg.h"
#include <WinBase.h>
#endif
#include <io.h>

#include "../../Utilities/Interfaces/ILog.h"
#include "../Interfaces/IOperatingSystem.h"
#include "../../Utilities/Interfaces/IThread.h"
#include "../../Utilities/Interfaces/IMemory.h"
#include "../../Utilities/Interfaces/IFileSystem.h"

template <typename T>
static inline T withUTF16Path(const char* path, T(*function)(const wchar_t*))
{
	size_t len = strlen(path) + 1;
	wchar_t buffer[FS_MAX_PATH];
	ASSERT(len < FS_MAX_PATH);

	MultiByteToWideChar(CP_UTF8, 0, path, (int)len, buffer, (int)len);

	return function(buffer);
}

extern "C"
{
bool fsMergeDirAndFileName(const char* dir, const char* path, char separator, size_t dstSize, char* dst);
void fsGetParentPath(const char* path, char* output);
}

#ifndef XBOX
static bool gInitialized = false;
static const char* gResourceMounts[RM_COUNT];

static char gApplicationPath[FS_MAX_PATH] = {};
static char gDocumentsPath[FS_MAX_PATH] = {};

bool initFileSystem(FileSystemInitDesc* pDesc)
{
	if (gInitialized)
	{
		LOGF(LogLevel::eWARNING, "FileSystem already initialized.");
		return true;
	}
	ASSERT(pDesc);

	for (uint32_t i = 0; i < RM_COUNT; ++i)
		gResourceMounts[i] = "";

	// Get application directory
	wchar_t utf16Path[FS_MAX_PATH];
	GetModuleFileNameW(0, utf16Path, FS_MAX_PATH);
	char applicationFilePath[FS_MAX_PATH] = {};
	WideCharToMultiByte(CP_UTF8, 0, utf16Path, -1, applicationFilePath, MAX_PATH, NULL, NULL);
	fsGetParentPath(applicationFilePath, gApplicationPath);
	gResourceMounts[RM_CONTENT] = gApplicationPath;
	gResourceMounts[RM_DEBUG] = gApplicationPath;

	// Get user directory
	PWSTR userDocuments = NULL;
	SHGetKnownFolderPath(FOLDERID_Documents, 0, NULL, &userDocuments);
	WideCharToMultiByte(CP_UTF8, 0, userDocuments, -1, gDocumentsPath, MAX_PATH, NULL, NULL);
	CoTaskMemFree(userDocuments);
	gResourceMounts[RM_DOCUMENTS] = gDocumentsPath;
	gResourceMounts[RM_SAVE_0] = gApplicationPath;

	// Override Resource mounts
	for (uint32_t i = 0; i < RM_COUNT; ++i)
	{
		if (pDesc->pResourceMounts[i])
			gResourceMounts[i] = pDesc->pResourceMounts[i];
	}

	//// Get app data directory
	//char appData[FS_MAX_PATH] = {};
	//PWSTR localAppdata = NULL;
	//SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &localAppdata);
	//pathLength = wcslen(localAppdata);
	//utf8Length = WideCharToMultiByte(CP_UTF8, 0, localAppdata, (int)pathLength, NULL, 0, NULL, NULL);
	//WideCharToMultiByte(CP_UTF8, 0, localAppdata, (int)pathLength, appData, utf8Length, NULL, NULL);
	//CoTaskMemFree(localAppdata);

	gInitialized = true;
	return true;
}

void exitFileSystem(void)
{
	gInitialized = false;
}
#endif

static bool fsDirectoryExists(const char* path)
{
	return withUTF16Path<bool>(path, [](const wchar_t* pathStr)
	{
		DWORD attributes = GetFileAttributesW(pathStr);
		return (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY));
	});
}

static bool fsCreateDirectory(const char* path)
{
	if (fsDirectoryExists(path))
	{
		return true;
	}

	char parentPath[FS_MAX_PATH] = { 0 };
	fsGetParentPath(path, parentPath);
	if (parentPath[0] != 0)
	{
		if (!fsDirectoryExists(parentPath))
		{
			fsCreateDirectory(parentPath);
		}
	}
	return withUTF16Path<bool>(path, [](const wchar_t* pathStr)
	{
		return ::CreateDirectoryW(pathStr, NULL) ? true : false;
	});
}

bool fsCreateResourceDirectory(ResourceDirectory resourceDir)
{
	return fsCreateDirectory(fsGetResourceDirectory(resourceDir));
}

time_t fsGetLastModifiedTime(ResourceDirectory rd, const char* fileName)
{
	char filePath[FS_MAX_PATH] = { 0 };
	if (!fsMergeDirAndFileName(fsGetResourceDirectory(rd), fileName, '\\', sizeof filePath, filePath))
		return 0;

	// Fix paths for Windows 7 - needs to be generalized and propagated
	//eastl::string path = eastl::string(filePath);
	//auto directoryPos = path.find(":");
	//eastl::string cleanPath = path.substr(directoryPos - 1);

	struct stat fileInfo = { 0 };
	stat(filePath, &fileInfo);
	return fileInfo.st_mtime;
}

struct WindowsFileStream
{
	HANDLE file_Handle;
	HANDLE fileMapping_Handle;
	LPVOID mapView;
};

#define WSD(name, fs) \
	struct WindowsFileStream* name = (struct WindowsFileStream*)(fs)->mUser.data

class WindowsErrorString
{
	LPVOID lpMsgBuf;
	char   utf8[FS_MAX_PATH];

public:
	WindowsErrorString()
	{
		DWORD error = GetLastError();

		FormatMessage(
		  FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
		    FORMAT_MESSAGE_IGNORE_INSERTS,
		  NULL,
		  error,
		  MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
		  (LPTSTR)&lpMsgBuf,
		  0,
		  NULL);

		if (!WideCharToMultiByte(
		      CP_UTF8, 0, (LPCWCH)lpMsgBuf, -1, utf8, sizeof utf8, NULL, NULL))
		{
			snprintf(utf8, sizeof utf8, "0x%x", error);
		}
	}

	~WindowsErrorString()
	{
		if (lpMsgBuf)
			LocalFree(lpMsgBuf);
	}

	const char* c_str()
	{
		return utf8;
	}
};

bool ioWindowsFsOpen(
  IFileSystem*      io,
  ResourceDirectory rd,
  const char*       fileName,
  FileMode          mode,
  FileStream*       fs)
{
	char filePath[FS_MAX_PATH];
	if (!fsMergeDirAndFileName(fsGetResourceDirectory(rd), fileName, '\\', sizeof filePath, filePath))
		return false;

	// Path utf-16 conversion
	size_t  filePathLen = strlen(filePath) + 1;
	wchar_t pathUtf16[FS_MAX_PATH];
	ASSERT(filePathLen < FS_MAX_PATH);
	MultiByteToWideChar(
	  CP_UTF8, 0, filePath, (int)filePathLen, pathUtf16, (int)filePathLen);

	HANDLE fh = NULL;
	{
		DWORD dwDesiredAccess       = 0;
		DWORD dwShareMode           = 0;
		DWORD dwCreationDisposition = OPEN_EXISTING;
		DWORD dwFlagsAndAttributes  = FILE_ATTRIBUTE_NORMAL;

		if (mode & FM_WRITE)
		{
			dwDesiredAccess |= GENERIC_WRITE;

			if (mode & FM_APPEND)
			{
				dwCreationDisposition = OPEN_ALWAYS;
			}
			else
			{
				dwCreationDisposition = CREATE_ALWAYS;
			}
		}

		if (mode & FM_READ)
		{
			dwDesiredAccess |= GENERIC_READ;
		}

		if (mode & FM_ALLOW_READ)
		{
			dwShareMode |= FILE_SHARE_READ;
		}

		fh = CreateFileW(
		  pathUtf16,
		  dwDesiredAccess,
		  dwShareMode,
		  NULL,
		  dwCreationDisposition,
		  dwFlagsAndAttributes,
		  NULL);
		if (fh == INVALID_HANDLE_VALUE)
		{
			LOGF(
			  eERROR,
			  "Failed to open file '%s': %s",
			  filePath,
			  WindowsErrorString().c_str());
			return false;
		}
	}

	WSD(stream, fs);
	stream->file_Handle        = fh;
	stream->fileMapping_Handle = INVALID_HANDLE_VALUE;
	stream->mapView            = NULL;

	fs->mMode  = mode;
	fs->pIO    = io;
	fs->mMount = fsGetResourceDirectoryMount(rd);

	if ((mode & FM_APPEND) && !io->Seek(fs, SBO_END_OF_FILE, 0))
	{
		io->Close(fs);
		return false;
	}
	return true;
}

static bool
ioWindowsFsMemoryMap(FileStream* fs, size_t* outSize, void const** outData)
{
	*outSize = 0;
	*outData = NULL;

	if (fs->mMode & FM_WRITE)
		return false;

	WSD(stream, fs);

	// mapped already
	if (!stream->mapView)
	{
		HANDLE fileMapping = CreateFileMappingW(
		  stream->file_Handle, NULL, PAGE_READONLY, 0, 0, NULL);
		if (!fileMapping)
		{
			LOGF(
			  eERROR,
			  "Failed to CreateFileMappingW, %s",
			  WindowsErrorString().c_str());
			return false;
		}

		if (GetLastError() == ERROR_ALREADY_EXISTS)
		{
			// Nothing wrong here. But this code must be unreachable
			(void)true;
		}

		LPVOID mem = MapViewOfFile(fileMapping, FILE_MAP_READ, 0, 0, 0);
		if (!mem)
		{
			LOGF(
			  eERROR,
			  "Failed to MapViewOfFile, %s",
			  WindowsErrorString().c_str());
			CloseHandle(fileMapping);
			return false;
		}

		stream->fileMapping_Handle = fileMapping;
		stream->mapView            = mem;
	}

	*outSize = fs->pIO->GetFileSize(fs);
	*outData = stream->mapView;
	return true;
}

static bool ioWindowsFsClose(FileStream* fs)
{
	WSD(stream, fs);

	if (stream->mapView && !UnmapViewOfFile(stream->mapView))
	{
		LOGF(eERROR, "Error unmapping file: %s", WindowsErrorString().c_str());
	}
	stream->mapView = NULL;

	if (stream->fileMapping_Handle != INVALID_HANDLE_VALUE)
	{
		CloseHandle(stream->fileMapping_Handle);
		stream->fileMapping_Handle = INVALID_HANDLE_VALUE;
	}

	if (
	  stream->file_Handle != INVALID_HANDLE_VALUE &&
	  !CloseHandle(stream->file_Handle))
	{
		LOGF(eERROR, "Error closing file: %s", WindowsErrorString().c_str());
		stream->file_Handle = INVALID_HANDLE_VALUE;
		return false;
	}

	stream->file_Handle = INVALID_HANDLE_VALUE;
	return true;
}

static size_t ioWindowsFsRead(FileStream* fs, void* dst, size_t size)
{
	WSD(stream, fs);

	size_t s = size;
	while (s)
	{
		DWORD ws = s > MAXDWORD ? MAXDWORD : (DWORD)s;
		DWORD wws;
		if (ReadFile(stream->file_Handle, dst, ws, &wws, NULL))
		{
			s -= wws;
			if (wws < ws)
				break;
			continue;
		}
		LOGF(
		  eERROR,
		  "Error reading %s to file after %s: %s",
		  humanReadableSize(size).str,
		  humanReadableSize(size - s).str,
		  WindowsErrorString().c_str());
		break;
	}

	return size - s;
}

static size_t ioWindowsFsWrite(FileStream* fs, const void* src, size_t size)
{
	WSD(stream, fs);

	size_t s = size;
	while (s)
	{
		DWORD ws = s > MAXDWORD ? MAXDWORD : (DWORD)s;
		DWORD wws;
		if (WriteFile(stream->file_Handle, src, ws, &wws, NULL))
		{
			s -= wws;
			if (wws < ws)
				break;
			continue;
		}
		LOGF(
		  eERROR,
		  "Error writing %s to file after %s: %s",
		  humanReadableSize(size).str,
		  humanReadableSize(size - s).str,
		  WindowsErrorString().c_str());
		break;
	}

	return size - s;
}

static ssize_t ioWindowsFsGetSize(FileStream* fs)
{
	WSD(stream, fs);
	LARGE_INTEGER fileSize = {};
	if (GetFileSizeEx(stream->file_Handle, &fileSize))
		return (ssize_t)fileSize.QuadPart;
	LOGF(eERROR, "Failed to get file size: %s", WindowsErrorString().c_str());
	return -1;
}

static ssize_t ioWindowsFsGetPosition(FileStream* fs)
{
	WSD(stream, fs);
	LARGE_INTEGER position = {};
	if (SetFilePointerEx(stream->file_Handle, {}, &position, FILE_CURRENT))
		return (ssize_t)position.QuadPart;
	LOGF(
	  eERROR, "Failed to get file position: %s", WindowsErrorString().c_str());
	return -1;
}

static bool
ioWindowsFsSeek(FileStream* fs, SeekBaseOffset baseOffset, ssize_t offset)
{
	LARGE_INTEGER position = {};

	position.QuadPart = offset;

	DWORD method = FILE_BEGIN;
	switch (baseOffset)
	{
	case SBO_START_OF_FILE:
		method = FILE_BEGIN;
		break;
	case SBO_CURRENT_POSITION:
		method = FILE_CURRENT;
		break;
	case SBO_END_OF_FILE:
		method = FILE_END;
		break;
	}

	WSD(stream, fs);
	if (SetFilePointerEx(stream->file_Handle, position, NULL, method))
		return true;
	LOGF(
	  eERROR,
	  "Failed to move/set file position (%s): %s",
	  humanReadableSSize(offset).str,
	  WindowsErrorString().c_str());
	return false;
}

static bool ioWindowsFsFlush(FileStream* fs)
{
	if (!(fs->mMode & FM_WRITE))
		return true;
	WSD(stream, fs);
	if (FlushFileBuffers(stream->file_Handle))
		return true;
	LOGF(eERROR, "Failed to flush file: %s", WindowsErrorString().c_str());
	return false;
}

static bool ioWindowsFsIsAtEnd(FileStream* fs)
{
	return ioWindowsFsGetPosition(fs) >= ioWindowsFsGetSize(fs);
}

#if !defined (XBOX)
static const char* ioWindowsFsGetResourceMount(ResourceMount mount)
{
	return gResourceMounts[mount];
}
#else
#define ioWindowsFsGetResourceMount NULL
#endif

static IFileSystem gWindowsFileIO = {
	ioWindowsFsOpen,
	ioWindowsFsClose,
	ioWindowsFsRead,
	ioWindowsFsWrite,
	ioWindowsFsSeek,
	ioWindowsFsGetPosition,
	ioWindowsFsGetSize,
	ioWindowsFsFlush,
	ioWindowsFsIsAtEnd,
	ioWindowsFsGetResourceMount,
	NULL,
	NULL,
	ioWindowsFsMemoryMap,
	NULL,
};

IFileSystem* pSystemFileIO = &gWindowsFileIO;
