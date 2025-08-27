/* Start Header
*****************************************************************/
/*!
\file client.cpp
\author Sean Tiu, Jaz Winn, Benjamin Chaing
\par Assignment 3
\date 19 Mar 2025
\brief
This file implements the client file which will be used to complement
a file transfer server.
Copyright (C) 2025 DigiPen Institute of Technology.
Reproduction or disclosure of this file or its contents without the
prior written consent of DigiPen Institute of Technology is prohibited.
*/
/* End Header
*******************************************************************/

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "Windows.h"		// Entire Win32 API...
#include "winsock2.h"		// ...or Winsock alone
#include "ws2tcpip.h"		// getaddrinfo()


// Tell the Visual Studio linker to include the following library in linking.
// Alternatively, we could add this file to the linker command-line parameters,
// but including it in the source code simplifies the configuration.
#pragma comment(lib, "ws2_32.lib")

#include <iostream>			// cout, cerr
#include <string>			// string
#include <vector>
#include <sstream>
#include <thread>
#include <array>
#include <mutex>
#include <fstream>
#include <filesystem>
#include <cerrno>
#include <unordered_map>
#include <iomanip>

//#define WINSOCK_VERSION     2 //  I commented this out as it was giving a warning for redefinition
#define WINSOCK_SUBVERSION  2
#define COMMAND_BYTE_MAX_POSITION 1
#define IP_ADDRESS_BYTE_MAX_POSITION 9
#define PORT_NUMBER_BYTE_MAX_POSITION 13
#define TEXT_LENGTH_BYTE_MAX_POSITION 21
#define MAX_STR_LEN         5000
#define MAX_BYTES			10000
#define RETURN_CODE_1       1
#define RETURN_CODE_2       2
#define RETURN_CODE_3       3
#define RETURN_CODE_4       4
#define QUIT_COMMAND		1

std::atomic<bool> quit{ false };
SOCKET clientTCPSocket;
SOCKET clientUDPSocket;
struct sockaddr_in localAddr;
sockaddr_in udpClientAddr;
sockaddr_in udpServerAddr;
std::array<uint8_t, 4> ipBytes{};
std::array<uint8_t, 2> tcpClientPortBytes;
std::array<uint8_t, 2> udpClientPortBytes;
std::mutex _stdoutMutex;
std::mutex recvMutex;

std::vector<std::string> fileNames;
std::string filePath{};

std::string const tempFileString = "temporaryfile.bin";
std::unordered_map<uint32_t, std::string> tempFiles;

char ipStr[20];

enum CMDID 
{
	UNKNOWN = (unsigned char) 0x0,
	REQ_QUIT = (unsigned char) 0x1,
	REQ_DOWNLOAD = (unsigned char) 0x2,
	RSP_DOWNLOAD = (unsigned char) 0x3,
	REQ_LISTFILES = (unsigned char) 0x4,
	RSP_LISTFILES = (unsigned char) 0x5,
	CMD_TEST = (unsigned char) 0x20,
	DOWNLOAD_ERROR = (unsigned char) 0x30
};

void forceDeleteFile(const std::string& filepath)
{
	try {
		if (std::filesystem::exists(filepath))
		{
			std::filesystem::permissions(filepath,
				std::filesystem::perms::owner_write | std::filesystem::perms::owner_read,
				std::filesystem::perm_options::add);

			// Attempt to delete the file
			if (std::filesystem::remove(filepath))
			{
				std::cout << "File deleted successfully: " << filepath << std::endl;
			}
			else
			{
				std::cerr << "Failed to delete file: " << filepath << std::endl;
			}
		}
		else
		{
			std::cerr << "File does not exist: " << filepath << std::endl;
		}
	}
	catch (const std::exception& e)
	{
		std::cerr << "Error deleting file: " << e.what() << std::endl;
	}
}

// Handle console closing (CTRL+C, X button, logoff, etc.)
BOOL WINAPI ConsoleHandler(DWORD signal) 
{
	if (signal == CTRL_CLOSE_EVENT || signal == CTRL_C_EVENT)
	{
		for (auto const& [id, temp] : tempFiles) {
			forceDeleteFile(temp);
		}
		shutdown(clientTCPSocket, SD_BOTH);
		closesocket(clientTCPSocket);
		shutdown(clientUDPSocket, SD_BOTH);
		closesocket(clientUDPSocket);
		WSACleanup();
		return TRUE;
	}
	return FALSE;
}

std::string checkDuplicateFilename(std::string name) {
	int duplicate = 0;

	std::filesystem::path fullpath = std::filesystem::path{ filePath } / std::filesystem::path{ name };
	std::filesystem::path stem = fullpath.stem();
	std::filesystem::path ext = fullpath.extension();
	std::string final = stem.string();

	while (std::filesystem::exists(fullpath)) {
		duplicate++;
		final = stem.string() + " (" + std::to_string(duplicate) + ")";
		fullpath.replace_filename(final);
		fullpath += ext;
	}

	return fullpath.string();
}

void writeToTempFile(const std::string& tempFilename, const std::vector<uint8_t>& data) 
{
	std::ofstream file(tempFilename, std::ios::binary | std::ios::app);
	if (!file) {
		std::cerr << "Error opening file: " << tempFilename << std::endl;
		return;
	}
	file.write(reinterpret_cast<const char*>(data.data()), data.size());
	file.close();
}

void finalizeDownload(const std::string& tempFilename, const std::string& finalFilename) 
{
	if (std::filesystem::exists(tempFilename)) 
	{
		std::filesystem::rename(tempFilename, finalFilename);
		std::cout << "Download completed! Renamed to: " << finalFilename << std::endl;
	}
	else 
	{
		std::cerr << "Error: Temporary file not found!" << std::endl;
	}
}



//Helper Function to Convert Ip Address String to Raw Bytes
std::array<uint8_t, 4> convertIPAddressToBytes(const std::string& ip)
{
	std::array<uint8_t, 4> ipBytes = { 0 }; // Initialize with 0
	struct in_addr addr {};

	if (inet_pton(AF_INET, ip.c_str(), &addr) == 1)
	{
		std::memcpy(ipBytes.data(), &addr.s_addr, 4); // Copy bytes
	}
	else
	{
		std::cerr << "Invalid IPv4 address!" << std::endl;
	}
	return ipBytes;
}

//Helper function to convert hex to ints
int ConvertHexToInt(char hex, unsigned int position)
{
	int value = 0;
	if (hex >= '0' && hex <= '9')
		value = hex - '0';
	else if (hex >= 'A' && hex <= 'F')
		value = hex - 'A' + 10;
	else if (hex >= 'a' && hex <= 'f')
		value = hex - 'a' + 10;
	else
		return 0;
	return value << (position * 4);
}
//Helper function to convert hex to chars
char ConvertHexToChar(char hex1, char hex0)
{
	int charValue{};
	charValue += ConvertHexToInt(hex0, 0);
	charValue += ConvertHexToInt(hex1, 1);
	return (char)charValue;
}

/*Thread Function To Recieve Messages without Blocking Input*/
void receiveMessage()
{
	int recvCode{};
	fd_set readfds;
	struct timeval timeout;

	timeout.tv_sec = 0;  // 0.5-second timeout
	timeout.tv_usec = 500000;

	while (!quit)
	{
		FD_ZERO(&readfds);
		FD_SET(clientTCPSocket, &readfds);

		// Wait until data is available or timeout occurs
		int activity = select(static_cast<int>(clientTCPSocket) + 1, &readfds, NULL, NULL, &timeout);
		if (activity == 0) 
		{
			if (quit)
			{
				break;
			}
			continue;  // Go back to while loop
		}
		else if (activity < 0) 
		{
			std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
			std::cerr << "select() error.\n";
			break;
		}


		std::vector<char> messageBuffer;
		uint32_t expectedLength = 0;

		char recvbuf[MAX_STR_LEN];
		recvCode = recv(clientTCPSocket, recvbuf, MAX_STR_LEN, 0);
		if (recvCode > 0)
		{

			messageBuffer.insert(messageBuffer.end(), recvbuf, recvbuf + recvCode);

			if (messageBuffer[0] == RSP_DOWNLOAD && recvCode >= 15) // DOWNLOAD REQUEST SUCCESS
			{
				std::lock_guard<std::mutex> usersLock{ _stdoutMutex };

				std::string newMessage{};
				char* buffer = reinterpret_cast<char*>(recvbuf);

				//Handle Raw Bytes
				unsigned short portNumber = (static_cast<unsigned char>(recvbuf[5]) << 8) | // Port Number
											(static_cast<unsigned char>(recvbuf[6]));

				if (portNumber != htons(udpClientAddr.sin_port))
				{
					std::cout << "Wrong port number received" << std::endl;
					continue;
				}

				unsigned short ip0 = static_cast<unsigned char>(recvbuf[1]); // Ip Address
				unsigned short ip1 = static_cast<unsigned char>(recvbuf[2]);
				unsigned short ip2 = static_cast<unsigned char>(recvbuf[3]);
				unsigned short ip3 = static_cast<unsigned char>(recvbuf[4]);

				unsigned int sessionID = (static_cast<unsigned char>(recvbuf[7]) << 24) |
					(static_cast<unsigned char>(recvbuf[8]) << 16) |
					(static_cast<unsigned char>(recvbuf[9]) << 8) |
					(static_cast<unsigned char>(recvbuf[10]));

				unsigned int length = (static_cast<unsigned char>(recvbuf[11]) << 24) |
					(static_cast<unsigned char>(recvbuf[12]) << 16) |
					(static_cast<unsigned char>(recvbuf[13]) << 8) |
					(static_cast<unsigned char>(recvbuf[14]));

				std::string clientipAddr(ipStr);

				std::string recvAddr = std::to_string(ip0) + '.' + std::to_string(ip1) + '.' + std::to_string(ip2) + '.' + std::to_string(ip3);
				if (recvAddr != clientipAddr)
				{
					std::cout << "Wrong Address Received" << std::endl;
					std::cout << "Client Address :" << clientipAddr << std::endl;
					std::cout << "Received Address " << recvAddr << std::endl;
					continue;
				}

				std::cout << "Session ID: " << sessionID << std::endl;

				std::string tempFilename = checkDuplicateFilename(tempFileString);
				tempFiles[sessionID] = tempFilename;

				std::cout << "Now downloading file: " << tempFilename << std::endl;

				socklen_t udpLen = sizeof(udpServerAddr);

				unsigned int originalLength = length;

				unsigned int currOffset{ 1 };
				unsigned int currACK{ 1 };

				//Let the server know we are here
				std::vector<unsigned int> datagram = { htonl(0) };
				const char* udpSendBuffer = reinterpret_cast<char*>(datagram.data());
				recvCode = sendto(clientUDPSocket, udpSendBuffer, 4, 0, (sockaddr*)&udpServerAddr, udpLen);

				auto start = std::chrono::steady_clock::now();
				auto interval = start;
				
				while (true) /// DONWLOADING IN PROGRESS
				{
				
					char udpRecvBuf[1000];
					std::lock_guard<std::mutex> recvlock{ recvMutex };

					int recvCode = recvfrom(clientUDPSocket, udpRecvBuf, sizeof(udpRecvBuf), 0,
										(struct sockaddr*)&udpServerAddr, &udpLen);

					if (recvCode < 0)
					{
						continue;
					}

					if (recvCode < 20)
					{
						continue;
					}

		

					unsigned int dlSessionID =		(static_cast<unsigned char>(udpRecvBuf[0]) << 24) |
													(static_cast<unsigned char>(udpRecvBuf[1]) << 16) |
													(static_cast<unsigned char>(udpRecvBuf[2]) << 8) |
													(static_cast<unsigned char>(udpRecvBuf[3]));

					if (dlSessionID != sessionID)
					{
						continue;
					}

					unsigned int fileLength =		(static_cast<unsigned char>(udpRecvBuf[4]) << 24) |
													(static_cast<unsigned char>(udpRecvBuf[5]) << 16) |
													(static_cast<unsigned char>(udpRecvBuf[6]) << 8) |
													(static_cast<unsigned char>(udpRecvBuf[7]));
					unsigned int fileOffset =		(static_cast<unsigned char>(udpRecvBuf[8]) << 24) |
													(static_cast<unsigned char>(udpRecvBuf[9]) << 16) |
													(static_cast<unsigned char>(udpRecvBuf[10]) << 8) |
													(static_cast<unsigned char>(udpRecvBuf[11]));
					unsigned int fileDataLength =	(static_cast<unsigned char>(udpRecvBuf[12]) << 24) |
													(static_cast<unsigned char>(udpRecvBuf[13]) << 16) |
													(static_cast<unsigned char>(udpRecvBuf[14]) << 8) |
													(static_cast<unsigned char>(udpRecvBuf[15]));

					unsigned int seqNumber =		(static_cast<unsigned char>(udpRecvBuf[16]) << 24) |
													(static_cast<unsigned char>(udpRecvBuf[17]) << 16) |
													(static_cast<unsigned char>(udpRecvBuf[18]) << 8) |
													(static_cast<unsigned char>(udpRecvBuf[19]));


					if (seqNumber != (currACK))
					{
						std::vector<unsigned int> datagram{htonl(sessionID), htonl(currACK -1)};
						char* udpSendBuffer = reinterpret_cast<char*>(datagram.data());
						recvCode = sendto(clientUDPSocket, udpSendBuffer, 8, 0, (sockaddr*)&udpServerAddr, udpLen);
						// std::cout << "Sequence not in sync" << std::endl;
						// std::cout << "Sequence Number: " << seqNumber << std::endl;
						// std::cout << "Current ACK: " << currACK << std::endl;
						continue;
					}

		
					std::vector<uint8_t> data{};
					
					for (unsigned int i = 0; i < fileDataLength; i++)
					{
						data.push_back(udpRecvBuf[i + 20]);
					}

					currOffset += fileDataLength;

					// std::string path = filePath + "\\temporaryfile.bin";
					writeToTempFile(tempFilename, data);

					std::vector<unsigned int> datagram{htonl(sessionID), htonl(seqNumber)};

					char* udpSendBuffer = reinterpret_cast<char*>(datagram.data());

					auto now = std::chrono::steady_clock::now();
					auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - interval).count();

					if (elapsed >= 2) {
						std::cout << "File is " << std::fixed << std::setprecision(2) <<
							static_cast<double>(fileOffset) / fileLength * 100 << "% downloaded!"
							<< std::endl;
						interval = now;
					}


					//sessionID, FileLength, FileOffset, FileDataLength, Sequence Number
					if (fileOffset + fileDataLength == fileLength)
					{
						datagram = { htonl(sessionID), htonl(currACK) };
						udpSendBuffer = reinterpret_cast<char*>(datagram.data());
						recvCode = sendto(clientUDPSocket, udpSendBuffer, 8, 0, (sockaddr*)&udpServerAddr, udpLen);

						std::string finalFilename = checkDuplicateFilename(fileNames[0]);
						finalizeDownload(tempFilename, finalFilename);
						fileNames.pop_back();

						auto timeTaken = std::chrono::duration_cast<std::chrono::seconds>(now - start).count();
						std::cout << "File has completed download in " << timeTaken << " seconds" << std::endl;
						double fileSizeMB = static_cast<double>(fileLength) / static_cast<double>(1024 * 1024);
						double downloadSpeed = fileSizeMB / timeTaken;
						std::cout << "File size (MB): " << fileSizeMB << ", Download speed : " << downloadSpeed << " MB/s" << std::endl;

						break;
					}


					// std::cout << "Sending Ack: Current ACK: " << currACK << ", session: " << sessionID << std::endl;
					recvCode = sendto(clientUDPSocket, udpSendBuffer, 8, 0, (sockaddr*)&udpServerAddr, udpLen);

					currACK = seqNumber + 1;
				}

				

			}
			else if (messageBuffer[0] == RSP_LISTFILES) /// LIST FILE PROTOCOL
			{
				char* buffer = reinterpret_cast<char*>(messageBuffer.data());

				//Handle Raw Bytes
				unsigned short fileNumber = (static_cast<unsigned char>(messageBuffer[1]) << 8) |
											(static_cast<unsigned char>(messageBuffer[2]));

				unsigned int listLength =	(static_cast<unsigned char>(messageBuffer[3]) << 24) |
											(static_cast<unsigned char>(messageBuffer[4]) << 16) |
											(static_cast<unsigned char>(messageBuffer[5]) << 8) |
											(static_cast<unsigned char>(messageBuffer[6]));

				if (expectedLength == 0) {
					expectedLength = listLength + 7;
				}
				
				if (expectedLength != messageBuffer.size()) continue;

				size_t offset{7};

				
				std::cout << "==========FILE LIST==========" << std::endl;


				for (int i = 0; i < fileNumber; i++)
				{
					unsigned int fileLength = (static_cast<unsigned char>(messageBuffer[offset]) << 24) |
						(static_cast<unsigned char>(messageBuffer[offset + 1]) << 16) |
						(static_cast<unsigned char>(messageBuffer[offset + 2]) << 8) |
						(static_cast<unsigned char>(messageBuffer[offset + 3]));

					std::string message{};

					for (unsigned int j = 4; j < fileLength + 4; j++)
					{
						message.push_back(messageBuffer[offset + j]);
					}

					std::cout << message << std::endl;

					offset += static_cast<size_t>(fileLength) + 4;

				}
				
				std::cout << "=============================" << std::endl;

				messageBuffer.clear();
				expectedLength = 0;
			}
			else if (messageBuffer[0] == DOWNLOAD_ERROR)
			{
				if (!fileNames.empty())
				{
					fileNames.clear();
				}
				std::cout << "Error received" << std::endl;
			}
			else
			{
				std::cout << "Invalid Command" << std::endl;
			}
		}
		else if (recvCode == 0)
		{
			std::cout << "Graceful Shutdown." << std::endl;
			quit = true;
			break;
		}
		else if (recvCode < 0)
		{
			quit = true;
			break;
		}
	}
}

void processInput() {
	int errorCode;
	int recvbuflen = MAX_STR_LEN;
	std::string sendbuf{};
	unsigned int messageSize{};
	//Sending To Server Starts Here
	while (!quit && std::getline(std::cin, sendbuf))
	{
		std::string data{};
		bool overflow = false;


		if (sendbuf == "/q") // Quit Command
		{
			data.push_back(REQ_QUIT);
			errorCode = send(clientTCPSocket, data.data(), 1, 0);
			quit = true;
			break;
		}
		else if (sendbuf == "/l") // List Files Command
		{
			data.push_back(REQ_LISTFILES);
			errorCode = send(clientTCPSocket, data.data(), 1, 0);

			if (errorCode == SOCKET_ERROR) {
				printf("send failed: %d\n", WSAGetLastError());
				closesocket(clientTCPSocket);
				WSACleanup();
				return;
			}
			continue;
		}
		else if (sendbuf.size() < 1) //If empty
		{
			quit = true;
			break;
		}
		else if (sendbuf.size() > 2 && sendbuf[0] == '/' && sendbuf[1] == 'd')
		{
			// Extract substring after the first space
			size_t firstSpace = sendbuf.find(' ');
			sendbuf = sendbuf.substr(firstSpace + 1);

			// Extract IP address and port
			size_t colonPos = sendbuf.find(':');
			if (colonPos == std::string::npos)
			{
				std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
				std::cout << "Wrong Format" << std::endl;
				std::cout << "Format : \"/d ipAddress::udpPortNumber (FILENAME) \" for downloading files." << std::endl;
				std::cout << "Format : \"/l\" to retreive filenames." << std::endl;
				continue;
			}
			size_t secondSpacePos = sendbuf.find(' ', colonPos);  // Space after the port number

			std::string ipAddress{};
			std::string portNo{};
			unsigned short port{};
			unsigned short portNetworkOrder{};

			ipAddress = sendbuf.substr(0, colonPos);

			if (secondSpacePos == std::string::npos) //If no message is provided, print the port number
			{
				portNo = sendbuf.substr(colonPos + 1, sendbuf.find_first_not_of("1234567890", colonPos + 1));
				port = static_cast<unsigned short>(std::stoi(portNo));
				portNetworkOrder = htons(port);

				sendbuf = sendbuf.substr(colonPos + 1, sendbuf.size());
				messageSize = static_cast<unsigned int>(sendbuf.size());
			}
			else
			{

				portNo = sendbuf.substr(colonPos + 1, secondSpacePos - colonPos - 1);

				port = static_cast<unsigned short>(std::stoi(portNo));
				portNetworkOrder = htons(port);

				sendbuf = sendbuf.substr(secondSpacePos + 1, sendbuf.size());
				messageSize = static_cast<unsigned int>(sendbuf.size());
			}

			ipBytes = convertIPAddressToBytes(ipAddress);

			data.push_back(REQ_DOWNLOAD);
			unsigned int convertedSize = htonl(messageSize);
			char* lengthBuffer = reinterpret_cast<char*>(&convertedSize);
			auto ipAddressBuffer = ipBytes;
			char* portBuffer = reinterpret_cast<char*>(&portNetworkOrder);

			data.push_back(ipAddressBuffer[0]);
			data.push_back(ipAddressBuffer[1]);
			data.push_back(ipAddressBuffer[2]);
			data.push_back(ipAddressBuffer[3]);
			data.push_back(portBuffer[0]);
			data.push_back(portBuffer[1]);
			data.push_back(lengthBuffer[0]);
			data.push_back(lengthBuffer[1]);
			data.push_back(lengthBuffer[2]);
			data.push_back(lengthBuffer[3]);
		}
		else
		{
			std::cout << "Format : \"/d ipAddress::udpPortNumber (FILENAME) \" for downloading files." << std::endl;
			std::cout << "Format : \"/l\" to retreive filenames." << std::endl;
			//quit = true;
			//break;
		}


		if (messageSize > MAX_STR_LEN && overflow) // If it's a large message
		{
			std::cout << "File name is too long" << std::endl;
			continue;
		}
		else // If it's a normal message
		{
			for (int i = 0; i < sendbuf.size(); ++i)
			{
				data.push_back(sendbuf[i]);
			}

			fileNames.push_back(sendbuf);

			errorCode = send(clientTCPSocket, data.data(), messageSize + 11, 0);

			if (errorCode == SOCKET_ERROR)
			{
				fileNames.pop_back();
				printf("send failed: %d\n", WSAGetLastError());
				closesocket(clientTCPSocket);
				WSACleanup();
				return;
			}
		}
	}
}


// This program requires one extra command-line parameter: a server hostname.
int main(int argc, char** argv)
{
	constexpr uint16_t port = 2048;

	// Get IP Address
	std::string host{};
	std::cout << "Server IP Address: ";
	std::getline(std::cin, host);

	std::cout << std::endl;

	// Get Port Number
	std::string tcpPortNumber;
	std::cout << "Server TCP Port Number: ";
	std::getline(std::cin, tcpPortNumber);

	std::cout << std::endl;

	std::string tcpPortString = tcpPortNumber;

	std::string udpServerPortNumber;
	std::cout << "Server UDP Port Number: ";
	std::getline(std::cin, udpServerPortNumber);

	std::cout << std::endl;

	std::string udpServerPortString = udpServerPortNumber;

	std::string udpClientPortNumber;
	std::cout << "Client UDP Port Number: ";
	std::getline(std::cin, udpClientPortNumber);
	std::cout << std::endl;


	std::cout << "Path: ";
	std::getline(std::cin, filePath);

	std::cout << std::endl;


	// -------------------------------------------------------------------------
	// Start up Winsock, asking for version 2.2.
	//
	// WSAStartup()
	// -------------------------------------------------------------------------

	// This object holds the information about the version of Winsock that we
	// are using, which is not necessarily the version that we requested.
	WSADATA wsaData{};
	SecureZeroMemory(&wsaData, sizeof(wsaData));

	// Initialize Winsock. You must call WSACleanup when you are finished.
	// As this function uses a reference counter, for each call to WSAStartup,
	// you must call WSACleanup or suffer memory issues.
	int errorCode = WSAStartup(MAKEWORD(WINSOCK_VERSION, WINSOCK_SUBVERSION), &wsaData);
	if (NO_ERROR != errorCode)
	{
		std::cerr << "WSAStartup() failed." << std::endl;
		return errorCode;
	}


	// -------------------------------------------------------------------------
	// Resolve a server host name into IP addresses (in a singly-linked list).
	//
	// getaddrinfo()
	// -------------------------------------------------------------------------

	// Object hints indicates which protocols to use to fill in the info.
	addrinfo tcpHints{};
	SecureZeroMemory(&tcpHints, sizeof(tcpHints));
	tcpHints.ai_family = AF_INET;			// IPv4
	tcpHints.ai_socktype = SOCK_STREAM;	// Reliable delivery
	tcpHints.ai_protocol = IPPROTO_TCP;	// TCP

	addrinfo* tcpInfo = nullptr;
	errorCode = getaddrinfo(host.c_str(), tcpPortString.c_str(), &tcpHints, &tcpInfo);
	if ((NO_ERROR != errorCode) || (nullptr == tcpInfo))
	{
		std::cerr << "getaddrinfo() failed." << std::endl;
		WSACleanup();
		return errorCode;
	}


	addrinfo udpServerHints{};
	SecureZeroMemory(&udpServerHints, sizeof(udpServerHints));
	udpServerHints.ai_family = AF_INET;			// IPv4
	udpServerHints.ai_socktype = SOCK_DGRAM;

	udpServerHints.ai_protocol = IPPROTO_UDP;	// UDP
	addrinfo* udpServerInfo = nullptr;
	errorCode = getaddrinfo(host.c_str(), udpServerPortNumber.c_str(), &udpServerHints, &udpServerInfo);
	if ((NO_ERROR != errorCode) || (nullptr == udpServerInfo))
	{
		std::cerr << "getaddrinfo() failed." << std::endl;
		WSACleanup();
		return errorCode;
	}

	addrinfo udpClientHints{};
	SecureZeroMemory(&udpClientHints, sizeof(udpClientHints));
	udpClientHints.ai_family = AF_INET;			// IPv4
	udpClientHints.ai_socktype = SOCK_DGRAM;
	udpClientHints.ai_protocol = IPPROTO_UDP;	// UDP

	addrinfo* udpClientInfo = nullptr;
	errorCode = getaddrinfo(nullptr, udpClientPortNumber.c_str(), &udpClientHints, &udpClientInfo);
	if ((NO_ERROR != errorCode) || (nullptr == udpClientInfo))
	{
		std::cerr << "getaddrinfo() failed." << std::endl;
		WSACleanup();
		return errorCode;
	}

	memset(&udpServerAddr, 0, sizeof(udpServerAddr));
	udpServerAddr.sin_family = AF_INET;
	udpServerAddr.sin_port = htons(static_cast<unsigned short>(std::stoi(udpServerPortNumber)));
	inet_pton(AF_INET, host.c_str(), &udpServerAddr.sin_addr);
	
	// -------------------------------------------------------------------------
	// Create a socket and attempt to connect to the first resolved address.
	//
	// socket()
	// connect()
	// -------------------------------------------------------------------------

	clientTCPSocket = socket(
		tcpInfo->ai_family,
		tcpInfo->ai_socktype,
		tcpInfo->ai_protocol);
	
	if (INVALID_SOCKET == clientTCPSocket)
	{
		std::cerr << "socket() failed." << std::endl;
		freeaddrinfo(tcpInfo);
		WSACleanup();
		return RETURN_CODE_2;
	}

	
	///Client UDP Socket

	clientUDPSocket = socket(
		udpClientInfo->ai_family,
		udpClientInfo->ai_socktype,
		udpClientInfo->ai_protocol);

	if (INVALID_SOCKET == clientUDPSocket)
	{
		std::cerr << "socket() failed." << std::endl;
		freeaddrinfo(udpServerInfo);
		WSACleanup();
		return RETURN_CODE_2;
	}

	errorCode = connect(
		clientTCPSocket,
		tcpInfo->ai_addr,
		static_cast<int>(tcpInfo->ai_addrlen));
	if (SOCKET_ERROR == errorCode)
	{
		std::cerr << "Unable to connect to server!" << std::endl;
		freeaddrinfo(tcpInfo);
		closesocket(clientTCPSocket);
		WSACleanup();
		return RETURN_CODE_3;
	}

	memset(&udpClientAddr, 0, sizeof(udpClientAddr));
	udpClientAddr.sin_family = AF_INET;
	udpClientAddr.sin_port = htons(static_cast<uint16_t>(std::stoi(udpClientPortNumber)));
	udpClientAddr.sin_addr.s_addr = INADDR_ANY;  // Bind to all available interfaces

	

	if (bind(clientUDPSocket, (struct sockaddr*)&udpClientAddr, sizeof(udpClientAddr)) == SOCKET_ERROR) 
	{
		std::cerr << "UDP client bind() failed." << std::endl;
		closesocket(clientUDPSocket);
		closesocket(clientTCPSocket);
		WSACleanup();
		return RETURN_CODE_4;
	}

	

	errorCode = connect(
		clientUDPSocket,
		udpServerInfo->ai_addr,
		static_cast<int>(udpServerInfo->ai_addrlen));
	if (SOCKET_ERROR == errorCode)
	{
		std::cerr << "Unable to connect to server!" << std::endl;
		freeaddrinfo(udpServerInfo);
		freeaddrinfo(tcpInfo);
		closesocket(clientTCPSocket);
		closesocket(clientUDPSocket);
		WSACleanup();
		return RETURN_CODE_3;
	}


	//Get Local Ip ADdress Information
	socklen_t addrLen = sizeof(localAddr);

	if (getsockname(clientTCPSocket, (struct sockaddr*)&localAddr, &addrLen) == 0) 
	{
		ipBytes.fill(0); 
		std::memcpy(ipBytes.data(), &localAddr.sin_addr.s_addr, 4);
		uint16_t port = ntohs(localAddr.sin_port);  // Convert to host byte order
		std::memcpy(tcpClientPortBytes.data(), &port, sizeof(port));
		

	}
	else 
	{
		perror("getsockname failed");
	}

	if (getsockname(clientUDPSocket, (struct sockaddr*)&udpClientAddr, &addrLen) == 0) 
	{
		std::memcpy(ipBytes.data(), &udpClientAddr.sin_addr.s_addr, 4);
		uint16_t port = udpClientAddr.sin_port;  // Convert port to host byte order
		
		std::memcpy(udpClientPortBytes.data(), &port, sizeof(port));

		
		inet_ntop(AF_INET, &udpClientAddr.sin_addr, ipStr, sizeof(ipStr)); // Convert binary to text

		std::cout << "Client IP Address: " << ipStr << std::endl;
		std::cout << "Client Port: " << ntohs(udpClientAddr.sin_port) << std::endl;

	}
	else 
	{
		perror("getsockname failed");
	}

	/*-----------------------------------------------------------------------------*/
	SetConsoleCtrlHandler(ConsoleHandler, TRUE); //Graceful Shutdown

	u_long enable = 1;
	ioctlsocket(clientTCPSocket, FIONBIO, &enable);
	ioctlsocket(clientUDPSocket, FIONBIO, &enable);

	//Recieve Messages Separately On Another Thread
	std::thread T_Commu(receiveMessage);
	
	// Receive input
	std::thread T_Main(processInput);

	T_Commu.join();
	T_Main.join();

	/*-----------------------------------------------------------------------------*/

	errorCode = shutdown(clientTCPSocket, SD_SEND);
	if (SOCKET_ERROR == errorCode)
	{
		std::cerr << "shutdown() failed." << std::endl;
	}
	closesocket(clientTCPSocket);

	errorCode = shutdown(clientUDPSocket, SD_SEND);
	if (SOCKET_ERROR == errorCode)
	{
		std::cerr << "shutdown() failed." << std::endl;
	}
	closesocket(clientUDPSocket);

	// -------------------------------------------------------------------------
	// Clean-up after Winsock.
	//
	// WSACleanup()
	// -------------------------------------------------------------------------

	for (auto const& [id, temp] : tempFiles) {
		forceDeleteFile(temp);
	}

	WSACleanup();
}
