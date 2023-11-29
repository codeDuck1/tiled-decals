/*
 * Copyright (c) 2017-2023 The Forge Interactive Inc.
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

#include "Network.h"
#include "../../Utilities/Interfaces/IFileSystem.h"
#include "../../Utilities/Interfaces/ILog.h"
#include "../../Utilities/Interfaces/IThread.h"
#include "../../Utilities/Threading/Atomics.h"

// NOTE: This flag is for debugging the daemon process.
// Enable it to force the application to connect to the ShaderServer daemon process.
// #define FORCE_CONNECT_TO_DAEMON

#ifdef _MSC_VER
#define tfrg_byteswap32(x)		_byteswap_ulong(x)
#else
#define tfrg_byteswap32(x)		__builtin_bswap32(x)
#endif

// NOTE: There is no good cross-platform method of checking endianness at compile time
static bool isLittleEndian()
{
	int i = 1;
	// to detect, we cast `i` to bytes and read the first one
	// hex			      00 00 00 01
	// if little endian: [ 1, 0, 0, 0]	-> true
	// if big endian   : [ 0, 0, 0, 1]	-> false
	return (int)*((unsigned char*)&i) == 1;
}

#define MSG_SHADER	's'
#define MSG_SUCCESS '\x00'
#define MSG_ERROR	'\x01'

#define HOST_IP_FILE "host-ip.txt"
#define SHADER_SERVER_FILE "shader-server.txt"
#define SHADER_SERVER_DEFAULT_PORT 6543
#define DAEMON_PORT 65432


#ifdef _WIN32
	#define DAEMON_CMD "Common_3\\Tools\\ForgeShadingLanguage\\server\\daemon.bat"
#else
	#define DAEMON_CMD "Common_3/Tools/ForgeShadingLanguage/server/daemon.command"
#endif


typedef struct ShaderServer
{
	SocketAddr mAddr;
	Mutex mLock;
	Socket mSock;
	ThreadHandle mThread;
	uint8_t* pUpdatedShaders;
	// NOTE: The server thread might read `mRunning` when the main thread 
	// is calling `exitShaderServer`. This is a race condition, and even though 
	// it doesn't have serious consequences, it can be easily side-stepped with an atomic.
	tfrg_atomic32_t mRunning;
	tfrg_atomic32_t mDidReload;
	bool mDidExitWithError;
} ShaderServer;

static ShaderServer gServer;


uint32_t decodeU32LE(uint8_t** pBuffer)
{
	uint32_t value;
	// NOTE: We can just cast and dereference here but I the memcpy is clearer,
	// and it should produce identical assembly.
	memcpy(&value, *pBuffer, sizeof(value));
	*pBuffer += sizeof(uint32_t);
	return isLittleEndian() ? value : tfrg_byteswap32(value);
}

// NOTE: Functions that allocate memory are undesirable, but this is a private
// implementation detail used to make `shaderServerMainLoop` a bit cleaner.
uint8_t* allocateAndReceiveAll(uint32_t msgSize, Socket* conn)
{
	uint8_t* buffer = (uint8_t*)tf_malloc(msgSize);
	memset(buffer, 0, msgSize);

	size_t total = 0;
	size_t remaining = msgSize;
	while (remaining) {
		size_t received = socketRecv(conn, buffer + total, remaining);
		total += received;
		remaining -= received;
		if (received == 0) {
			if (remaining) {
				tf_free(buffer);
				return NULL;
			}
			else {
				break;
			}
		}
	}
	return buffer;

}

void shaderServerMainLoop(void* pUserData)
{
	ShaderServer* server = (ShaderServer*)pUserData;
	Socket conn;
	SocketAddr addr;
	const uint32_t maxFails = 5;
	uint32_t failCount = 0;

	while (tfrg_atomic32_load_acquire(&server->mRunning))
	{
		if (!socketAccept(&server->mSock, &conn, &addr))
		{
			if (++failCount >= maxFails)
			{
				LOGF(eERROR, 
					"`socketAccept` has failed %u times in a row. "
					"This is not supposed to happen, and likely means something is wrong with the network. "
					"ShaderServer will now stop trying to accept new connections.",
					maxFails
				);
				server->mDidExitWithError = true;
				break;
			}
			continue;
		}
		failCount = 0;

		uint16_t port;
		char host[SOCKET_HOST_MAX_SIZE];
		socketAddrToHostPort(&addr, host, sizeof(host), &port);
		LOGF(eDEBUG, "Receiving shader upload from host at `%s:%u`", host, (uint32_t)port);
		
		// NOTE: These are warnings and not errors since in theory they should never happen unless
		// something has gone seriously wrong with the network (i.e. kernel memory corruption).
		// However, if a random client is trying to connect to ShaderServer the warnings will inform
		// the developer that something strange/unexpected is happening to their device.
		char msgAndSize[5];
		if (socketRecv(&conn, &msgAndSize, 5) < 5) 
		{
			LOGF(eWARNING, "Failed to read upload header (5 bytes), aborting shader upload...");
			socketDestroy(&conn);
			continue;
		}
		if (msgAndSize[0] != MSG_SHADER)
		{
			LOGF(eWARNING, "Invalid upload header tag byte `%c` - expected `%c`, aborting shader upload...", msgAndSize[0], MSG_SHADER);
			socketDestroy(&conn);
			continue;
		}

		uint8_t* ptrSize = (uint8_t*)&msgAndSize[1];
		uint32_t msgSize = decodeU32LE(&ptrSize) - 5;

		uint8_t* buffer = allocateAndReceiveAll(msgSize, &conn);
		if (buffer == NULL)
		{
			LOGF(eWARNING, "Uploaded shader data did not have the correct size, aborting shader upload...");
			socketDestroy(&conn);
			continue;
		}

		char r = MSG_SUCCESS;
		if (socketSend(&conn, &r, 1) < 1) 
		{
			LOGF(eWARNING, "Failed to send success message to connected client");
		}
		
		socketDestroy(&conn);

		MutexLock lock(server->mLock);

		if (server->pUpdatedShaders)
			tf_free(server->pUpdatedShaders);
		server->pUpdatedShaders = buffer;

		tfrg_atomic32_store_release(&server->mDidReload, 1);
	}
}

bool readShaderServerFile(char* host, uint16_t* port)
{
	ASSERT(host && port);	
	memcpy(host, "0.0.0.0", 7);
	*port = SHADER_SERVER_DEFAULT_PORT;

	// NOTE: If the user did not set `RD_SHADER_BINARIES` before this function is called, then you get the following error:
	//		"Trying to get an unset resource directory '0', make sure the resourceDirectory is set on start of the application"
	//
	// It might be better to have this:
	//		"ShaderServer requires that resource directory `RD_SHADER_BINARIES` is set before initialization. "
	//		"Please ensure you called `fsSetPathForResourceDir(..., RD_SHADER_BINARIES, ...)` in your application."
	//
	fsGetResourceDirectory(RD_SHADER_BINARIES);

	FileStream stream;
	if (!fsOpenStreamFromPath(RD_SHADER_BINARIES, SHADER_SERVER_FILE, FM_READ, &stream))
	{
		LOGF(eINFO, "Failed to read device address from shader server file `%s` - using default address `0.0.0.0:%d`", 
			SHADER_SERVER_FILE, SHADER_SERVER_DEFAULT_PORT);
		return true;
	}

	// Read `isEnabled` byte and comma that follows so we can read the rest of the file later with one call to `fsReadFromStream`
	char enabled[2] = {};
	fsReadFromStream(&stream, enabled, 2);
	if (enabled[0] == '0')
	{
		LOGF(
			eWARNING,
			"ShaderServer has been DISABLED by the host using IDE configuration options. Shaders will not be updated dynamically on the device "
			"when they are recompiled on the host. If this behaviour is desired then you can ignore this warning. "
			"If you want to re-enable ShaderServer you need to set `EnableShaderServer = true` in the `FSLShader` IDE configuration panel. "
			"This message is here to remind everyone to re-enable ShaderServer if it has been disabled for whatever reason."
		);
		return false;
	}
	
	char hostPort[2 * SOCKET_HOST_MAX_SIZE] = {};
	size_t nRead = fsReadFromStream(&stream, hostPort, sizeof(hostPort));
	fsCloseStream(&stream);
	hostPort[nRead] = 0;

	const char* sep = (const char*)memchr(hostPort, '@', sizeof(hostPort));
	if (!sep)
	{
		LOGF(eWARNING, "Shader server file `%s` contains invalid address: `%s` - using default address `0.0.0.0:%d`", 
			SHADER_SERVER_FILE, hostPort, SHADER_SERVER_DEFAULT_PORT);
		return true;
	}

	*port = (uint16_t)atoi(sep + 1);
	memcpy(host, hostPort, sep - hostPort);
	hostPort[sep - hostPort] = 0;
	return true;
}

bool connectToShaderServerDaemon()
{
	FileStream stream;
	if (!fsOpenStreamFromPath(RD_SHADER_BINARIES, "host-ip.txt", FM_READ, &stream))
	{
		LOGF(
			 eERROR,
			 "Failed to host address from `host-ip.txt`. "
			 "Please ensure `ShaderServerDaemon` is running by executing `%s` in a terminal.",
			 DAEMON_CMD
		);
		return false;
	}

	char host[SOCKET_HOST_MAX_SIZE] = {};
	size_t nRead = fsReadFromStream(&stream, host, sizeof(host));
	fsCloseStream(&stream);
	host[nRead] = 0;
	
	SocketAddr addr;
	if (!socketAddrFromHostPort(&addr, host, DAEMON_PORT))
	{
		LOGF(eERROR, "`host-ip.txt` contained invalid address. This is probably an internal error.");
		return false;
	}

	LOGF(eDEBUG, "Connecting to `ShaderServerDaemon` on host PC at `%s:%u`", host, DAEMON_PORT);

	Socket sock;
	if (!socketCreateClient(&sock, &addr))
	{
		LOGF(
			 eERROR,
			 "Failed to connect to `ShaderServerDaemon` on address `%s:%d`. "
			 "Please ensure `ShaderServerDaemon` is running by executing `%s` in a terminal.",
			 host,
			 DAEMON_PORT,
			 DAEMON_CMD
		);
		return false;
	}
	socketDestroy(&sock);
	return true;
}


bool platformInitShaderServer(void)
{
	if (gServer.mThread)
		return true;

	uint16_t port = 0;
	char host[SOCKET_HOST_MAX_SIZE] = {};
	bool isEnabled = readShaderServerFile(host, &port);
	if (!isEnabled)
		return true;

	if (!initNetwork())
		return false;

	if (!initMutex(&gServer.mLock))
		return false;

	// NOTE: Some platforms do not have a way of easily determining the device IP from the host PC.
	// To solve this, on these platforms a server is run that receives requests from the device and
	// extracts the device IP from the request. While general, this heavyweight system should only
	// be used if absolutely necessary.
#if defined(NX64) || defined(TARGET_IOS) || defined(FORCE_CONNECT_TO_DAEMON)
	if (!connectToShaderServerDaemon())
		return false;
#endif
	
	// NOTE: Creating an address with `host == NULL` creates a `wildcard address` (0.0.0.0)
	// However, if we want to listen for IPV6, we need to specify a special sentinal value.
	// This is the quickest way to do that with the least amount of code
	const char* realHost = memchr(host, ':', sizeof(host)) != NULL
		? SOCKET_HOST_ANY6
		: SOCKET_HOST_ANY;
	if (!socketAddrFromHostPort(&gServer.mAddr, realHost, port))
		return false;

	if (!socketCreateServer(&gServer.mSock, &gServer.mAddr, -1))
		return false;

	tfrg_atomic32_store_release(&gServer.mRunning, 1);
	ThreadDesc threadDesc = { shaderServerMainLoop , &gServer, "Shader Server" };
	if (!initThread(&threadDesc, &gServer.mThread))
	{
		LOGF(eERROR, "Failed initialize the mainloop thread for ShaderServer. This is likely an internal error in the Threading API.");
		tfrg_atomic32_store_release(&gServer.mRunning, 0);
		socketDestroy(&gServer.mSock);
		gServer.mThread = INVALID_THREAD_ID;
		return false;
	}
	
	// NOTE: We are actually listening on `0.0.0.0`, but we want the user to recogize the correct
	// device address from the console message. If an address was read from `shader-server.txt`,
	// then that will be displayed in the message with the real address in brackets (`0.0.0.0`).
	// If we failed to read `shader-server.txt` then host == `0.0.0.0`, so we avoid the extra text.
	char extraBuf[SOCKET_HOST_MAX_SIZE * 2] = {};
	snprintf(extraBuf, sizeof(extraBuf), " (`0.0.0.0:%u`)", port);
	const char* extra = strcmp(host, "0.0.0.0") == 0 ? "" : extraBuf;

	LOGF(eINFO, "Shader Server listening on `%s:%u`%s", host, (uint32_t)port, extra);

	return true;
}

void platformExitShaderServer(void)
{
	if (!gServer.mThread)
		return;

	tfrg_atomic32_store_release(&gServer.mRunning, 0);
	socketDestroy(&gServer.mSock);
	joinThread(gServer.mThread);
	gServer.mThread = INVALID_THREAD_ID;

	ASSERT(!gServer.mDidExitWithError && "ShaderServer mainloop was interrupted due to too many errors.");

	destroyMutex(&gServer.mLock);

	if (gServer.pUpdatedShaders)
		tf_free(gServer.pUpdatedShaders);

	exitNetwork();
}


bool platformShaderServerGetBinary(const char* path, void** pByteCode, uint32_t* pByteCodeSize)
{
	if (!gServer.mThread)
		return false;

	MutexLock lock(gServer.mLock);

	uint8_t* ptr = gServer.pUpdatedShaders;
	if (!ptr)
		return false;

	// NOTE: Even for a large number of shaders the loop below is quite fast, so we just search
	// through all the shaders instead of having to worry about additional memory allocations 
	// to store the parsed data/hashmaps/etc.
	uint32_t nShaders = decodeU32LE(&ptr);
	for (uint32_t i = 0; i < nShaders; ++i)
	{
		uint32_t fileNameSize = decodeU32LE(&ptr);
		uint32_t byteCodeSize = decodeU32LE(&ptr);
		const char* fileName = (const char*)ptr;
		ptr += fileNameSize;
		ptr += 1;
		uint8_t* byteCode = ptr;
		ptr += byteCodeSize;

		if (strncmp(fileName, path, FS_MAX_PATH) == 0)
		{
			LOGF(eDEBUG, "Updated shader %s - %u bytes", fileName, byteCodeSize);
			*pByteCode = (void*)byteCode;
			*pByteCodeSize = byteCodeSize;
			return true;
		}
	}

	return false;
}

// NOTE: Since `requestReload` is not thread safe, this function allows us to 
// call `requestReload` on the main thread when shaders have been uploaded,
// and exit the application when testing (by returning true).
bool platformShaderServerShouldQuit(void)
{
	if (tfrg_atomic32_store_release(&gServer.mDidReload, 0) == 1) 
	{
#if defined(AUTOMATED_TESTING)
			return true;
#else
			ReloadDesc desc{ RELOAD_TYPE_SHADER };
			requestReload(&desc);
#endif
	}
	return false;
}
