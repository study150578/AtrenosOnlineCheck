#include <stdlib.h>
#include <winSock2.h>
#include <stdio.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <string.h>
#include <windns.h>

#pragma comment(lib, "Dnsapi.lib")
#pragma comment(lib, "Ws2_32.lib")

#define PORT 25565
#define SERVER_NAME "kpc101.aternos.me"
#define TIMEOUT_SEC 5

int status;
int server_check(const char* hostname,int port);

int varint(unsigned char* buf, int val)
{
    int count =0;
    while(1)
    {
        if((val & ~0x7F)==0)
        {
            buf[count++] = (unsigned char)val;
            return count;
        }
        buf[count++] = (unsigned char)((val & 0x7F) | 0x80);
        val >>=7;

    }
}

int read_varint(unsigned char* buf, int* out_val) {
    int value = 0, position = 0, i = 0;
    while (1) {
        unsigned char byte = buf[i++];
        value |= (byte & 0x7F) << position;
        if ((byte & 0x80) == 0) break;
        position += 7;
    }
    *out_val = value;
    return i;
}

int resolve_minecraft_srv(const char* hostname, char* out_target, int* out_port) {
    char srv_name[256];
    snprintf(srv_name, sizeof(srv_name), "_minecraft._tcp.%s", hostname);

    PDNS_RECORD pDnsRecord = NULL;
    DNS_STATUS status = DnsQuery_A(srv_name, DNS_TYPE_SRV, DNS_QUERY_STANDARD, NULL, &pDnsRecord, NULL);

    if (status == 0 && pDnsRecord != NULL) {
        if (pDnsRecord->wType == DNS_TYPE_SRV) {
            memset(out_target,0,256);
            strncpy(out_target, pDnsRecord->Data.Srv.pNameTarget, 256);
            *out_port = pDnsRecord->Data.Srv.wPort;
            DnsRecordListFree(pDnsRecord, DnsFreeRecordList);
            return 1;
        }
        DnsRecordListFree(pDnsRecord, DnsFreeRecordList);
    }
    return 0;
}


int main(int argc,char *argv[])
{
    // Initilising the windows socket-->
    WSADATA wsadata;
    int wsaresult  = WSAStartup(MAKEWORD(2,2),&wsadata);

    if(wsaresult!=0)
    {
        printf("WSA starup failed,Error: \n",wsaresult);
        return 1;
    }
    
    // if(argc<2)
    // {
    //     printf("Enter the server name after the program name \n");
    //     WSACleanup();
    //     return -1;
    // }
    
    const char* server_name= (argc > 1) ? argv[1] : SERVER_NAME;
    int server_port = (argc >= 3) ? atoi(argv[2]):PORT;

    // if(argc>=3){

    //     server_port = atoi(argv[2]);
    //     if(server_port <= 0 || server_port > 65535){
    //         printf("Invalid Port Numeber , PORT should be in range [0,65535)\n");
    //     }
    // }else{
    //     server_port = PORT;
    // }
    
    printf("------------------Server Online ?--------------------------\n");

    int isOnline = server_check(server_name,server_port);

    printf("--------------------------------------------------------------\nRESULT:   %d \n",isOnline);

    WSACleanup();
    return 0;
}



int server_check(const char* hostname,int port)
{
    // 1. Resolve SRV Record for Aternos dynamic port
    char real_hostname[256];
    memset(real_hostname,0,sizeof(hostname));

    strncpy(real_hostname, hostname, sizeof(real_hostname)-1);
    int real_port = port;

    if (resolve_minecraft_srv(hostname, real_hostname, &real_port)) {
        printf("  Resolved SRV -> IP Host: %s | Port: %d\n", real_hostname, real_port);
    } else {
        printf("  No SRV record found. Connecting to %s:%d\n", hostname, port);
    }

    // 1.Variables-->>
    struct addrinfo hints,*res=NULL;
    SOCKET socket_fd;
    char port_string[16];

    // 2.Defining the connection specifications->>
    memset(&hints,0,sizeof(hints)); // Setting the value inside hints to 0(means nothing);
    hints.ai_family = AF_UNSPEC;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_socktype = SOCK_STREAM;

    snprintf(port_string,sizeof(port_string),"%d",real_port);

    // 3. Getting the ip of the server->>
    status = getaddrinfo(real_hostname,port_string,&hints,&res);
    
    if(status!=0){
        printf("Failed to get the server ip, Error: %d \n \n",status);
        return -1;
    }

    // 4.Create a socket->>

    socket_fd = socket(res->ai_family,SOCK_STREAM,IPPROTO_TCP);
    if(socket_fd == INVALID_SOCKET){
        printf("Socket creating failed , Error: %d\n",WSAGetLastError());
        freeaddrinfo(res);
        return -1;
    }

    //5.Connect to server->>
    DWORD timeout = 10000;
    setsockopt(socket_fd,SOL_SOCKET,SO_RCVTIMEO,(char*)&timeout,sizeof(timeout));

    printf("Attempting to connect...\n");

    status = connect(socket_fd,res->ai_addr,(int)res->ai_addrlen);
    if(status==0){
        printf("Proxy is open , Checking for Minecraft server..\n");
    }
    if(status!=0){
        closesocket(socket_fd);
        freeaddrinfo(res);
        return -1;
    }

    // Construct Minecraft packet --:
    unsigned char packet[512];
    int p = 0;

    unsigned char payload[512];
    int len = 0;

    len += varint(payload+len,0x00);
    len += varint(payload+len,47);

    // write Hostname length + hostname string
    int host_len = (int)strlen(hostname);
    len += varint(payload+len,host_len);

    memcpy(payload+len,hostname,host_len);
    len += host_len;

    //Write port
    payload[len++] = (unsigned char)((real_port >> 8) & 0xFF);
    payload[len++] = (unsigned char)(real_port & 0xFF);

    // Next state = 1(status)
    len += varint(payload + len, 1);

    // Finally writing packet length header + payload
    p += varint(packet+p,len);
    memcpy(packet+p,payload,len);
    p+= len;

    // Send Handshake
    if (send(socket_fd, (char*)packet, p, 0) == SOCKET_ERROR) {
        printf(" Failed to send handshake. \n");
        closesocket(socket_fd);
        freeaddrinfo(res);
        return 0;
    }

    // Send Status Request Packet (Length 1, Packet ID 0x00)
    unsigned char status_req[] = { 0x01, 0x00 };
    if (send(socket_fd, (char*)status_req, 2, 0) == SOCKET_ERROR) {
        printf(" Failed to send Status packet. \n");
        closesocket(socket_fd);
        freeaddrinfo(res);
        return 0;
    }

    // Read Server Response
    char buffer[2048];
    int bytes_received = recv(socket_fd, buffer, sizeof(buffer) - 1, 0);

    if(bytes_received == -1)
    {
        printf("(recv) failed , WSAlast error: %d\n",WSAGetLastError());
    }

    closesocket(socket_fd);
    freeaddrinfo(res);

    printf("bytes_received = %d\n",bytes_received);

    // Check if response contains valid JSON signature (Aternos returns valid JSON when online)
    if (bytes_received > 0) {
        
        int offset = 0;
        int tmp;
        
        offset += read_varint((unsigned char*)buffer + offset, &tmp); // skip packet length
        offset += read_varint((unsigned char*)buffer + offset, &tmp); // skip packet ID (0x00)
        offset += read_varint((unsigned char*)buffer + offset, &tmp); // skip JSON string length
        
        char* json = buffer + offset;   // <-- this is where the REAL JSON text starts
        json[bytes_received-offset] = '\0';

      //  printf("RAW RESPONSE: \n%s\n\n", json);

        if(strstr(json,"waiting in queue")!=NULL)
        {
            printf("Server is in queue , wait for few min !\n");
            return 0;
        }
        if(strstr(json,"offline")!=NULL)
        {
            printf("The server is offline(SLEEPING) \n");
            return 0;
        }
        if(strstr(json,"version")||strstr(json,"description"))
        {
            printf("The server is ONLINE!\n");
            return 1;
        }

        // if (strstr(buffer, "version") || strstr(buffer, "description") || strstr(buffer, "players")) {
        //     printf("  The Server is ONLINE!\n");
        //     return 1;
        // }
    }

    printf("  The Server is OFFLINE! (Proxy responded, but Minecraft server is closed)\n");
    return 0;
}