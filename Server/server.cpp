/* Start Header
*****************************************************************/
/*!
\file server.cpp
\author Sean Tiu, Jaz Winn, Benjamin Chaing
\par Assignment 3
\date 19 Mar 2025
\brief
This file implements the server logic that response and sends file over to the 
client.
Copyright (C) 2025 DigiPen Institute of Technology.
Reproduction or disclosure of this file or its contents without the
prior written consent of DigiPen Institute of Technology is prohibited.
*/
/* End Header
*******************************************************************/
/*******************************************************************************
 * A multi-threaded TCP/IP server application with non-blocking sockets
 ******************************************************************************/

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "Windows.h"		// Entire Win32 API...
 // #include "winsock2.h"	// ...or Winsock alone
#include "ws2tcpip.h"		// getaddrinfo()

// Tell the Visual Studio linker to include the following library in linking.
// Alternatively, we could add this file to the linker command-line parameters,
// but including it in the source code simplifies the configuration.
#pragma comment(lib, "ws2_32.lib")

#include <iostream>			// cout, cerr
#include <string>			// string
#include <map>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <sstream>

#include "taskqueue.h"

#ifndef WINSOCK_VERSION
#define WINSOCK_VERSION     2
#endif


#define WINSOCK_SUBVERSION  2
#define MAX_STR_LEN         1000
#define RETURN_CODE_1       1
#define RETURN_CODE_2       2
#define RETURN_CODE_3       3
#define RETURN_CODE_4       4

unsigned int UDP_MAX_BUFFER = 1000;
unsigned int WINDOW_SIZE = 4;
unsigned int TIME_OUT = 500000;
unsigned int FAIL_COUNT = 20;


enum CMDID {
	UNKNOWN = (unsigned char)0x0,
	REQ_QUIT = (unsigned char)0x1,
	REQ_DOWNLOAD = (unsigned char)0x2,
	RSP_DOWNLOAD = (unsigned char)0x3,
	REQ_LISTFILES = (unsigned char)0x4,
	RSP_LISTFILES = (unsigned char)0x5,
	CMD_TEST = (unsigned char)0x20, // not inuse
	DOWNLOAD_ERROR = (unsigned char)0x30

};

struct GoBackN {
	uint32_t acknumber{};
	std::string clientIP{};
	int clientPort{};

};
// map to keep track of GobackN
std::unordered_map< uint32_t, std::queue<GoBackN>> UDPreceiverMap;
std::mutex mapMutex;
std::mutex recvMutex;
std::mutex listenMutex;
//container to store client ip and port
std::map<SOCKET, std::pair<std::string, std::string>> clientIPPORT;
std::map<std::string, unsigned int> config;
SOCKET* ptr_UDPsocket;
std::string path;
uint32_t sessions = 0;


bool execute(SOCKET clientSocket);
void disconnect(SOCKET& listenerSocket);
void ReadConfig() {
	std::ifstream file{ "config.txt" };
	if (!file) {
		std::cout << "Failed to open config file" << std::endl;
		std::cout << "Reverting to default values" << std::endl;
		return;
	}

	std::string line;
	while (std::getline(file, line)) {
		std::istringstream iss { line };
		std::string var, delim, val;

		iss >> var >> delim >> val;

		config[var] = std::stoi(val);
	}

	if (config.size() == 3) {
		UDP_MAX_BUFFER = config["UDP_MAX_BUFFER"];
		WINDOW_SIZE = config["WINDOW_SIZE"];
		FAIL_COUNT = config["FAIL_COUNT"];
	}
	else {
		std::cout << "Fail to read config , reverting to default values" << std::endl;
	}

}

int main()
{
	ReadConfig();
	std::string TCPportNumber, UDPportNumber;

	while(true){
		
		std::cout << "Server TCP Port Number: ";
		std::getline(std::cin, TCPportNumber);
		if (TCPportNumber.empty()) {
			std::cout << "TCP port number empty" << std::endl;
			continue;
		}


		std::cout << "Server UDP Port Number: ";
		std::getline(std::cin, UDPportNumber);

		if (UDPportNumber.empty()) {
			TCPportNumber.clear();
			std::cout << "UDP port number empty" << std::endl;
			continue;
		}

		std::cout << "Path: ";
		while (std::getline(std::cin, path)) {
			if (std::filesystem::exists(path) && std::filesystem::is_directory(path)) {
				break;
			}
			else {
				path.clear();
				std::cout << "Filepath does not exist or is not a directory." << std::endl;
				std::cout << "Path: ";
				continue;
			}
		}
		
		break;
	}


	const std::string TCPportString = TCPportNumber;
	const std::string UDPportString = UDPportNumber;

	// -------------------------------------------------------------------------
	// Start up Winsock, asking for version 2.2.
	//
	// WSAStartup()
	// -------------------------------------------------------------------------

	// This object holds the information about the version of Winsock that we
	// are using, which is not necessarily the version that we requested.
	WSADATA wsaData{};

	// Initialize Winsock. You must call WSACleanup when you are finished.
	// As this function uses a reference counter, for each call to WSAStartup,
	// you must call WSACleanup or suffer memory issues.
	int errorCode = WSAStartup(MAKEWORD(2, 2), &wsaData);
	if (errorCode != NO_ERROR)
	{
		std::cerr << "WSAStartup() failed." << std::endl;
		return errorCode;
	}

	//std::cout
	//	<< "Winsock version: "
	//	<< static_cast<int>(LOBYTE(wsaData.wVersion))
	//	<< "."
	//	<< static_cast<int>(HIBYTE(wsaData.wVersion))
	//	<< "\n"
	//	<< std::endl;


	// -------------------------------------------------------------------------
	// Resolve own host name into IP addresses (in a singly-linked list).
	//
	// getaddrinfo()
	// -------------------------------------------------------------------------
	// Object hints indicates which protocols to use to fill in the info.
	addrinfo TCPhints{};
	SecureZeroMemory(&TCPhints, sizeof(TCPhints));
	TCPhints.ai_family = AF_INET;			// IPv4
	// For UDP use SOCK_DGRAM instead of SOCK_STREAM.
	TCPhints.ai_socktype = SOCK_STREAM;	// Reliable delivery
	// Could be 0 for autodetect, but reliable delivery over IPv4 is always TCP.
	TCPhints.ai_protocol = IPPROTO_TCP;	// TCP
	// Create a passive socket that is suitable for bind() and listen().
	TCPhints.ai_flags = AI_PASSIVE;

	// CREATE hints for UDP
	addrinfo UDPhints{};
	SecureZeroMemory(&UDPhints, sizeof(UDPhints));
	UDPhints.ai_family = AF_INET;			// IPv4
	// For UDP use SOCK_DGRAM instead of SOCK_STREAM.
	UDPhints.ai_socktype = SOCK_DGRAM;	// Reliable delivery
	// Could be 0 for autodetect, but reliable delivery over IPv4 is always TCP.
	UDPhints.ai_protocol = IPPROTO_UDP;	// UDP
	// Create a passive socket that is suitable for bind() and listen().
	UDPhints.ai_flags = AI_PASSIVE;

	char host[MAX_STR_LEN];
	gethostname(host, MAX_STR_LEN);

	addrinfo* TCPinfo = nullptr;
	{
		
		errorCode = getaddrinfo(host, TCPportString.c_str(), &TCPhints, &TCPinfo);
		if ((NO_ERROR != errorCode) || (nullptr == TCPinfo))
		{
			std::cerr << "getaddrinfo() failed." << std::endl;
			WSACleanup();
			return errorCode;
		}

		/* PRINT SERVER IP ADDRESS AND PORT NUMBER */
		char serverIPAddr[MAX_STR_LEN];
		struct sockaddr_in* serverAddress = reinterpret_cast<struct sockaddr_in*> (TCPinfo->ai_addr);
		inet_ntop(AF_INET, &(serverAddress->sin_addr), serverIPAddr, INET_ADDRSTRLEN);
		getnameinfo(TCPinfo->ai_addr, static_cast <socklen_t> (TCPinfo->ai_addrlen), serverIPAddr, sizeof(serverIPAddr), nullptr, 0, NI_NUMERICHOST);
		std::cout << std::endl;
		std::cout << "TCP Server IP Address: " << serverIPAddr << std::endl;
		std::cout << "TCP Server Port Number: " << TCPportString << std::endl;
	}

	addrinfo* UDPinfo = nullptr;
	{
		//same for UDP
		
		errorCode = getaddrinfo(host, UDPportString.c_str(), &UDPhints, &UDPinfo);
		if ((NO_ERROR != errorCode) || (nullptr == UDPinfo))
		{
			std::cerr << "getaddrinfo() failed." << std::endl;
			WSACleanup();
			return errorCode;
		}

		/* PRINT SERVER IP ADDRESS AND PORT NUMBER */
		char serverIPAddr[MAX_STR_LEN];
		struct sockaddr_in* serverAddress = reinterpret_cast<struct sockaddr_in*> (UDPinfo->ai_addr);
		inet_ntop(AF_INET, &(serverAddress->sin_addr), serverIPAddr, INET_ADDRSTRLEN);
		getnameinfo(UDPinfo->ai_addr, static_cast <socklen_t> (UDPinfo->ai_addrlen), serverIPAddr, sizeof(serverIPAddr), nullptr, 0, NI_NUMERICHOST);
		std::cout << std::endl;
		std::cout << "UDP Server IP Address: " << serverIPAddr << std::endl;
		std::cout << "UDP Server Port Number: " << UDPportString << std::endl;
	}


	// -------------------------------------------------------------------------
	// Create a socket and bind it to own network interface controller.
	//
	// socket()
	// bind()
	// -------------------------------------------------------------------------

	//Socket TCP
	SOCKET TCPlistenerSocket = socket(
		TCPhints.ai_family,
		TCPhints.ai_socktype,
		TCPhints.ai_protocol);
	if (TCPlistenerSocket == INVALID_SOCKET)
	{
		std::cerr << "TCP socket() failed." << std::endl;
		freeaddrinfo(TCPinfo);
		WSACleanup();
		return 1;
	}

	//Bind TCP
	errorCode = bind(
		TCPlistenerSocket,
		TCPinfo->ai_addr,
		static_cast<int>(TCPinfo->ai_addrlen));
	if (errorCode != NO_ERROR)
	{
		std::cerr << "TCP bind() failed." << std::endl;
		closesocket(TCPlistenerSocket);
		TCPlistenerSocket = INVALID_SOCKET;
	}

	if (TCPlistenerSocket == INVALID_SOCKET)
	{
		std::cerr << "TCP bind() failed." << std::endl;
		WSACleanup();
		return 2;
	}

	freeaddrinfo(TCPinfo);

	//socket UDP
	SOCKET UDPSocket = socket(
		UDPhints.ai_family,
		UDPhints.ai_socktype,
		UDPhints.ai_protocol);
	if (UDPSocket == INVALID_SOCKET)
	{
		std::cerr << "TCP socket() failed." << std::endl;
		freeaddrinfo(UDPinfo);
		WSACleanup();
		return 1;
	}

	//bind UDP
	errorCode = bind(
		UDPSocket,
		UDPinfo->ai_addr,
		static_cast<int>(UDPinfo->ai_addrlen));
	if (errorCode != NO_ERROR)
	{
		std::cerr << "UDP bind() failed." << std::endl;
		closesocket(UDPSocket);
		UDPSocket = INVALID_SOCKET;
	}

	if (UDPSocket == INVALID_SOCKET)
	{
		std::cerr << "UDP bind() failed." << std::endl;
		WSACleanup();
		return 2;
	}

	//retrieve socket address
	ptr_UDPsocket = &UDPSocket;

	//std::thread udpRecv(UDPreceiver);

	freeaddrinfo(UDPinfo);
	
	// -------------------------------------------------------------------------
	// Set a socket in a listening mode and accept 1 incoming client.
	//
	// listen()
	// accept()
	// -------------------------------------------------------------------------

	errorCode = listen(TCPlistenerSocket, SOMAXCONN);
	if (errorCode != NO_ERROR)
	{
		std::cerr << "listen() failed." << std::endl;
		closesocket(TCPlistenerSocket);
		WSACleanup();
		return 3;
	}

	{
		const auto onDisconnect = [&]() { disconnect(TCPlistenerSocket); };
		auto tq = TaskQueue<SOCKET, decltype(execute), decltype(onDisconnect)>{10, 20, execute, onDisconnect};
		while (TCPlistenerSocket != INVALID_SOCKET)
		{
			sockaddr clientAddress{};
			SecureZeroMemory(&clientAddress, sizeof(clientAddress));
			int clientAddressSize = sizeof(clientAddress);
			SOCKET clientSocket = accept(
				TCPlistenerSocket,
				&clientAddress,
				&clientAddressSize);
			if (clientSocket == INVALID_SOCKET)
			{
				break;
			}
			


			char clientIPAddr[MAX_STR_LEN];
			char clientPort[MAX_STR_LEN];
			getpeername(clientSocket, &clientAddress, &clientAddressSize);
			getnameinfo(&clientAddress, clientAddressSize, clientIPAddr, sizeof(clientIPAddr), clientPort, sizeof(clientPort), NI_NUMERICHOST);
			std::cout << std::endl;
			std::cout << "Client IP Address: " << clientIPAddr << std::endl;
			std::cout << "Client Port Number: " << clientPort << std::endl;

			clientIPPORT[clientSocket] = std::make_pair(clientIPAddr, clientPort);

			tq.produce(clientSocket);

			//UDPreceiver();
		}
	}

	// -------------------------------------------------------------------------
	// Clean-up after Winsock.
	//
	// WSACleanup()
	// -------------------------------------------------------------------------
	//udpRecv.join();
	WSACleanup();
}

void disconnect(SOCKET& listenerSocket)
{


	if (listenerSocket != INVALID_SOCKET)
	{
		shutdown(listenerSocket, SD_BOTH);
		closesocket(listenerSocket);
		listenerSocket = INVALID_SOCKET;
	}

	if (*ptr_UDPsocket != INVALID_SOCKET)
	{
		shutdown(*ptr_UDPsocket, SD_BOTH);
		closesocket(*ptr_UDPsocket);
		*ptr_UDPsocket = INVALID_SOCKET;
		ptr_UDPsocket = nullptr;
	}
}




void UDPsendfile(const std::filesystem::path& path, const uint32_t sessionid, const sockaddr_in clientAddress, const std::string ip, const int port) {
	std::ifstream file(path.string().c_str(), std::ios::binary | std::ios::ate);
	if (!file) {
		std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
		std::cerr << "Error: Could not open file." << std::endl;
		return;
	}

	int fileLength = (int)(file.tellg());
	file.seekg(0, std::ios::beg); //reset ptr

	std::vector<uint8_t> filedata(fileLength);

	if (!file.read(reinterpret_cast<char*>(filedata.data()), fileLength)) {
		std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
		std::cout << "Fail to read from file" << std::endl;
		return;
	}

	/*******************SEND MESSAGE************************/

	int headersize = 20; // session id 4 + file length 4 + file offset 4 + file datalength 4;
	// max datalength able to be send per packet after minusing off header
	int maxSendDataSize = UDP_MAX_BUFFER - headersize;
	//count number of packets need
	int packets = (int)ceil((double)(filedata.size()) / (double)(maxSendDataSize));
	int base = 1; // start of packet window
	int packetseq = 1;
	bool quit{ false };
	int failcount = 0;
	Sleep(100);
	{
		std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
		std::cout << "Session ID: " << sessionid << ", Sending file " << path.filename().string() <<" to IP " << ip << " port " << port << std::endl;
	}


	while (true) {


		while ((packetseq < (int)(base + WINDOW_SIZE)) && !(packetseq > packets)) { //and for any files less tha window size

			std::string sendmessage;
			uint32_t fileOffSet = (packetseq-1) * maxSendDataSize;

			//add session id
			uint32_t n_sessionid = htonl(sessionid);
			sendmessage.append(reinterpret_cast<const char*>(&n_sessionid), sizeof(n_sessionid));

			//add file length
			uint32_t n_fileLength = htonl(fileLength);
			sendmessage.append(reinterpret_cast<const char*>(&n_fileLength), sizeof(n_fileLength));

			//add file offset
			uint32_t n_fileOffSet = htonl(fileOffSet);
			sendmessage.append(reinterpret_cast<const char*>(&n_fileOffSet), sizeof(n_fileOffSet));

			//add file data length
			uint32_t datalength{};
			if (packetseq < (packets)) { // -1 cause the last packet is usually less than max buffer
				datalength = maxSendDataSize;
			}
			else { //last packet to send file data
				datalength = fileLength - ((packetseq-1) * maxSendDataSize);
			}
			uint32_t n_datalength = htonl(datalength);
			sendmessage.append(reinterpret_cast<const char*>(&n_datalength), sizeof(n_datalength));

			uint32_t n_seqNumber = htonl(packetseq);

			//add sequence number
			sendmessage.append(reinterpret_cast<const char*>(&n_seqNumber), sizeof(n_seqNumber));

			//add file data
			sendmessage.append(reinterpret_cast<const char*>(filedata.data() + (fileOffSet)), datalength);

			///This is meant for debugging
			char clientIP[INET_ADDRSTRLEN]; // Buffer for IPv4 address
			sockaddr_in* addr_in = (sockaddr_in*)&clientAddress;

			// Convert binary IP to human-readable string
			inet_ntop(AF_INET, &(addr_in->sin_addr), clientIP, INET_ADDRSTRLEN);

			// Convert port number from network byte order to host byte order
			uint16_t clientPort = ntohs(addr_in->sin_port);

			/*std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
			std::cout << "Session ID: " << sessionid << " Sending packet " << packetseq << " to " << clientIP << ":" << clientPort << std::endl;*/


			int errorCode = sendto(*ptr_UDPsocket, sendmessage.data(), (int)sendmessage.size(), 0, (sockaddr*)&clientAddress, sizeof(clientAddress));

			if (errorCode == -1)
			{
				perror("sendto Failed");
			}

			packetseq++;

		}

		std::lock_guard<std::mutex> listenlock{ listenMutex };

		//retreive ack
		fd_set read_fds;
		FD_ZERO(&read_fds);
		FD_SET(*ptr_UDPsocket, &read_fds);

		struct timeval timeout;
		timeout.tv_sec = 0;
		timeout.tv_usec = TIME_OUT;


		int activity = select((int)(*ptr_UDPsocket + 1), &read_fds, nullptr, nullptr, &timeout); // may wrong

		if(activity>0){

			char buffer[1024];
			struct sockaddr_in clientAddr;
			socklen_t len = sizeof(clientAddr);

			// Receive data
			std::lock_guard<std::mutex> recvlock{ recvMutex };
			int bytes = recvfrom(*ptr_UDPsocket, buffer, sizeof(buffer), 0,
				(struct sockaddr*)&clientAddr, &len);

			if (bytes > 0) {
				char ipStr[INET_ADDRSTRLEN];
				inet_ntop(AF_INET, &clientAddr.sin_addr, ipStr, INET_ADDRSTRLEN);
				std::string senderIP = ipStr;
				unsigned short senderPort = ntohs(clientAddr.sin_port);
				struct {
					uint32_t session;
					uint32_t ackNumber;
				} packet;

				if (bytes >= sizeof(packet)) {
					std::memcpy(&packet, buffer, sizeof(packet));
					packet.session = ntohl(packet.session);
					packet.ackNumber = ntohl(packet.ackNumber);
					//std::cout << "ACK Received: " << packet.ackNumber << std::endl;

					{
						std::lock_guard<std::mutex> lock{ mapMutex };
						/*std::cout << "Inserting: " << packet.ackNumber << std::endl;
						std::cout << "This is session : " << sessionid << ", this message is for session: " << packet.session << std::endl;*/
						UDPreceiverMap[packet.session].push(GoBackN{ packet.ackNumber, senderIP, (int)senderPort });
					}
				}
			}



			std::lock_guard<std::mutex> lock{ mapMutex };
			//std::cout << UDPreceiverMap[sessionid].size() << std::endl;
			while (UDPreceiverMap[sessionid].size() > 0) {
				// ACK received
				GoBackN GBNackPacket;
				GBNackPacket = UDPreceiverMap[sessionid].front();
				UDPreceiverMap[sessionid].pop();
				
				
				//std::cout << "Base: " << base << std::endl;
				if (GBNackPacket.acknumber < (uint32_t)base) {
					//std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
					//std::cout << "EDGE CASE: " << GBNackPacket.acknumber << std::endl;
					
					packetseq = base;
					if (packetseq == 0)
					{
						packetseq = 1;
					}
					//Sleep(500);
					continue; // Ignore duplicate ACKs
				}

				if (GBNackPacket.acknumber >= (uint32_t)base) {
					/*std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
					std::cout << "Map ACK received: " << GBNackPacket.acknumber << std::endl;*/
					base = (GBNackPacket.acknumber + 1);
				}

				if (GBNackPacket.acknumber >= (uint32_t)(packets))
				{
					/*std::lock_guard<std::mutex> usersLock{ _stdoutMutex };*/
					std::cout << "Download Complete " << std::endl;
					return; /// Finish the download
				}
			}
			
		}
		else {
			std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
			///Needs a way to break of the loop incase something bad happens, if not this will timeout indefinitely

			std::cout << "Timeout" << std::endl; //resend packets
			packetseq = base;
			failcount++;
			if (failcount >= (int)FAIL_COUNT) {
				std::cout << "Server has failed to recieve ACK for " << FAIL_COUNT * TIME_OUT << " ms." << std::endl;
				std::cout << "aborting" << std::endl;
				return;
			}
		}
		

	}




	return;
}



bool execute(SOCKET clientSocket)
{


	//lamdas
	auto TCPSendMessageLamda = [](const std::string& sendmessage, const SOCKET socket) {
		int numberoftimes = 1; // only need send once by default
		if (sendmessage.size() > MAX_STR_LEN) {
			// count the number of times you have to send to the server
			numberoftimes = (int)(std::ceil((double)sendmessage.size() / (double)MAX_STR_LEN));

		}

		size_t bytessent{};
		for (int n{}; n < numberoftimes; n++) {
			size_t remaining = sendmessage.size() - bytessent;
			size_t chunksize = min(MAX_STR_LEN, remaining);

			int errorCode = send(socket, sendmessage.data() + bytessent, (int)chunksize, 0);

			bytessent += chunksize;
			if (SOCKET_ERROR == errorCode)
			{
				std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
				std::cerr << "send() failed" << std::endl;
				break;
			}

		}

	};

	auto buildmessage = [](std::string& sendmessage, CMDID command, const std::string& ipAdress, const std::string& ipPort, uint32_t sessionID ,const std::string text, bool singlecommand = false) { // single command means only insert the command
		// Append command to sendmessage
		sendmessage.push_back(command);

		if (singlecommand == true) return;

		if (ipAdress.empty() || ipPort.empty()) return;

		std::string ipstring = ipAdress;
		std::string portstring = ipPort;

		// Convert IP address to binary form
		in_addr adr{};
		uint16_t port{};
		//if (inet_pton(AF_INET, ipstring.c_str(), &adr) != 1) {
		//	throw std::runtime_error("Invalid IP address");
		//}
		inet_pton(AF_INET, ipstring.c_str(), &adr);
		// Convert port to integer and then to network byte order
		port = static_cast<uint16_t>(std::stoi(portstring));
		port = htons(port); // Convert to network byte order

		// Convert text length to network byte order
		uint32_t textlength = htonl(static_cast<uint32_t>(text.length()));
		uint32_t id = htonl(static_cast<uint32_t>(sessionID));


		// Append IP address (4 bytes)
		sendmessage.append(reinterpret_cast<const char*>(&adr.s_addr), sizeof(adr.s_addr));

		// Append port (2 bytes)
		sendmessage.append(reinterpret_cast<const char*>(&port), sizeof(port));

		sendmessage.append(reinterpret_cast<const char*>(&id), sizeof(id));


		if (text.empty()) return;

		// Append text length (4 bytes)
		sendmessage.append(reinterpret_cast<const char*>(&textlength), sizeof(textlength));
		if (textlength > 0) sendmessage += text; // text message

	};

	auto retrievefiles = [](const std::string& filepath) -> std::vector<std::string> {
		std::vector<std::string> filenames;
		for (auto& directoryPath : std::filesystem::directory_iterator(path)) {
			std::string filepath = directoryPath.path().string();
			std::replace(filepath.begin(), filepath.end(), '\\', '/');

			if (!directoryPath.is_directory()) {
				filenames.push_back(directoryPath.path().filename().string());
			}
		}

		return filenames;
	};


	// -------------------------------------------------------------------------
	// Receive some text and send it back.
	//
	// recv()
	// send()
	// -------------------------------------------------------------------------

	bool stay = true;

	// Enable non-blocking I/O on a socket.
	u_long enable = 1;
	ioctlsocket(clientSocket, FIONBIO, &enable);

	while (true)
	{

		std::vector<char> response;
		size_t totalreceived = 0;
		size_t expectedLength = 0;
		int headercount = 11; // 1 + 4 + 2 + 4
		int bytes{};
		std::string msg;
		while (true) {
			char tempbuffer[MAX_STR_LEN];
			bytes = recv(clientSocket, tempbuffer, sizeof(tempbuffer), 0);


			/*std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
			std::cout << bytes << std::endl;*/

			if (bytes > 0) {
				response.insert(response.end(), tempbuffer, tempbuffer + bytes);
				totalreceived += bytes;

				if (expectedLength == 0 && (response[0] == REQ_LISTFILES)) {//server returns a REQ_LISTFILES
					break;
				}

				if (bytes >= headercount && expectedLength == 0) {
					u_long msglength;
					std::memcpy(&msglength, response.data() + 7, 4); // Read 7 bytes for Text Length
					expectedLength = ntohl(msglength); // Convert from network byte order to host byte order
				}
				else if (bytes == 1 && expectedLength == 0) { // if single byte command
					break;
				}

				if (totalreceived >= (expectedLength + headercount)) {

					msg.append(response.data() + headercount, response.size() - headercount); // retreive text
					if (expectedLength != msg.size()) {
						std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
						std::cout << "Error invalid message length" << std::endl;
						//invalid message length
						break;
					}

					break;
				}

			}
			else if (bytes == SOCKET_ERROR || bytes == 0)break;

		}

		if (bytes == SOCKET_ERROR) {
			size_t errorCode = WSAGetLastError();
			if (errorCode == WSAEWOULDBLOCK)
			{
				// A non-blocking call returned no data; sleep and try again.
				using namespace std::chrono_literals;
				std::this_thread::sleep_for(200ms);

				std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
				//std::cerr << "trying again..." << std::endl;
				continue;
			}
			if (errorCode == WSAECONNRESET)
			{
				std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
				std::cerr << "client close" << std::endl;
				break;
			}
			std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
			std::cerr << "recv() failed." << std::endl;
			break;
		}
		else if (bytes == 0) {
			std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
			std::cerr << "Graceful shutdown." << std::endl;
			break;
		}

		std::string text(response.data(), totalreceived);

		//std::string text;// for testing
		//text.push_back(REQ_LISTFILES);

		// default socket to send (current client socket)
		SOCKET sendSocket = clientSocket;

		if (text == "*")
		{
			std::lock_guard<std::mutex> usersLock{ _stdoutMutex };
			std::cout << "Requested to close the server!" << std::endl;
			stay = false;
			break;
		}

		std::string sendmessage;
		if (text[0] == REQ_QUIT) {
			break;
		}
		if (text[0] == REQ_LISTFILES) {
			//count all files (non direcotry) in the file path
			std::vector<std::string> filenames = retrievefiles(path);

			sendmessage.push_back(RSP_LISTFILES);
			
			uint16_t numberoffiles = htons(static_cast<uint16_t>(filenames.size()));

			sendmessage.append(reinterpret_cast<const char*>(&numberoffiles), sizeof(numberoffiles));

			//find length of filelist 
			uint32_t count = 0;
			for (auto& files : filenames) {

				count += 4; // 4 for filename length
				count += static_cast<uint32_t>(files.size()); // size of the file name, 1 char 1 byte

			}

			uint32_t lengthoffilelist = htonl(count);

			sendmessage.append(reinterpret_cast<const char*>(&lengthoffilelist), sizeof(lengthoffilelist));

			for (auto file = filenames.begin(); file != filenames.end(); file++) {

				//insert filename length
				uint32_t filenameLength = htonl(static_cast<uint32_t>(file->size()));
				sendmessage.append(reinterpret_cast<const char*>(&filenameLength), sizeof(filenameLength));

				//insert filename
				sendmessage += *file;
			}

		}
		else if (text[0] == REQ_DOWNLOAD) {

			CMDID command = (CMDID)text[0];

			const int headercount = 11; // count of bytes for header + ipaddress + port + textlength

			uint32_t ipBinary;
			std::memcpy(&ipBinary, &text[1], sizeof(ipBinary)); // start from 1
			char ipStr[INET_ADDRSTRLEN];
			inet_ntop(AF_INET, &ipBinary, ipStr, INET_ADDRSTRLEN);
			std::string IPaddress = ipStr;

			uint16_t portNetwork;
			std::memcpy(&portNetwork, &text[5], sizeof(portNetwork));
			int _port = ntohs(portNetwork);
			std::string port = std::to_string(_port);

			std::cout << "Port Number Received: " << port << std::endl;

			//retrieve filename length
			uint32_t fileNameLength = 0;
			std::memcpy(&fileNameLength, &text[7], sizeof(fileNameLength));
			fileNameLength = ntohl(fileNameLength);

			//retrieve filename
			std::string filename = msg;

			//search file
			std::vector<std::string> files = retrievefiles(path);

			//find file in the vector of files
			
			auto fileIt = std::find(files.begin(), files.end(), filename);

			if (fileIt != files.end()) {

				// get file full path
				std::filesystem::path filepath = std::filesystem::path(path) / filename;

				//TODO send UDP file to client
				sockaddr_in clientAddr;
				clientAddr.sin_family = AF_INET; // IPv4
				clientAddr.sin_port = htons(std::stoi(port)); // Port in network byte order

				// Convert the string IP address to binary format
				if (inet_pton(AF_INET, IPaddress.c_str(), &clientAddr.sin_addr) <= 0) {
					std::cerr << "Invalid adress " << IPaddress << std::endl;
					return 1;
				}

				uint32_t sessionid = ++sessions;



				std::string submsg; // sessionID and filelength portion
				//sessionid = htonl(sessionid); // TEMP 

				submsg.append(reinterpret_cast<const char*>(&sessionid), sizeof(sessionid));

				
				uint32_t filelength = htonl(static_cast<uint32_t>(std::filesystem::file_size(filepath)));

				submsg.append(reinterpret_cast<const char*>(&filelength), sizeof(filelength));

				buildmessage(sendmessage, RSP_DOWNLOAD, IPaddress,port, sessionid ,submsg);

				// send message thgan send udp
				TCPSendMessageLamda(sendmessage, sendSocket);
				sendmessage.clear(); // clear so app wont send again

				UDPsendfile(filepath, sessionid, clientAddr, IPaddress, _port);

			}
			else {
				buildmessage(sendmessage, DOWNLOAD_ERROR, std::string(), std::string(), 0 ,std::string(), true);
			}
			


		}

		if (!sendmessage.empty()) {
			TCPSendMessageLamda(sendmessage, sendSocket);
		}
		
	}


	// -------------------------------------------------------------------------
	// Shut down and close sockets.
	//
	// shutdown()
	// closesocket()
	// -------------------------------------------------------------------------
	// remove client socket
	clientIPPORT.erase(clientSocket);
	shutdown(clientSocket, SD_BOTH);
	closesocket(clientSocket);
	return stay;
}


