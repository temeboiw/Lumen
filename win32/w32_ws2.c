/* Lumen native x64 WS2_32 compatibility shim.
 * Winsock initialization and byte-order helpers are available. The kernel
 * does not yet expose a socket transport, so network operations fail honestly.
 */
#include <stdint.h>
#include <stddef.h>
#define EXPORT __declspec(dllexport)
static int wsa_error = 10093; /* WSAENOTINITIALISED */
static void zero_bytes(void *p, size_t n) { uint8_t *b=(uint8_t *)p; while(n--) *b++=0; }
static intptr_t no_transport(void) { wsa_error=10050; return -1; }
EXPORT int WSAStartup(uint16_t requested, void *data) {
    unsigned major=requested&0xffu, minor=(requested>>8)&0xffu;
    if (!data || !((major==2 && minor<=2) || (major==1 && minor<=1))) return 10092;
    zero_bytes(data,408);
    ((uint16_t *)data)[0]=requested;
    ((uint16_t *)data)[1]=0x0202;
    wsa_error=0;
    return 0;
}
EXPORT int WSACleanup(void) { wsa_error=0; return 0; }
EXPORT int WSAGetLastError(void) { return wsa_error; }
EXPORT void WSASetLastError(int e) { wsa_error=e; }
EXPORT uint16_t htons(uint16_t v) { return (uint16_t)((v<<8)|(v>>8)); }
EXPORT uint16_t ntohs(uint16_t v) { return htons(v); }
EXPORT uint32_t htonl(uint32_t v) { return ((v&0x000000ffu)<<24)|((v&0x0000ff00u)<<8)|((v&0x00ff0000u)>>8)|((v&0xff000000u)>>24); }
EXPORT uint32_t ntohl(uint32_t v) { return htonl(v); }
EXPORT uint32_t inet_addr(const char *s) {
    uint32_t oct[4]={0,0,0,0}; unsigned part=0, digits=0;
    if(!s) return 0xffffffffu;
    for(;*s;s++) {
        if(*s>='0'&&*s<='9') { oct[part]=oct[part]*10u+(unsigned)(*s-'0'); if(oct[part]>255u)return 0xffffffffu; digits++; }
        else if(*s=='.' && part<3 && digits) { part++; digits=0; }
        else return 0xffffffffu;
    }
    if(part!=3 || !digits) return 0xffffffffu;
    return oct[0] | (oct[1]<<8) | (oct[2]<<16) | (oct[3]<<24);
}
EXPORT intptr_t socket(void) { return no_transport(); }
EXPORT intptr_t connect(void) { return no_transport(); }
EXPORT intptr_t bind(void) { return no_transport(); }
EXPORT intptr_t listen(void) { return no_transport(); }
EXPORT intptr_t accept(void) { return no_transport(); }
EXPORT intptr_t send(void) { return no_transport(); }
EXPORT intptr_t recv(void) { return no_transport(); }
EXPORT intptr_t closesocket(void) { wsa_error=10038; return -1; }
EXPORT intptr_t shutdown(void) { return no_transport(); }
EXPORT intptr_t ioctlsocket(void) { return no_transport(); }
EXPORT intptr_t setsockopt(void) { return no_transport(); }
EXPORT intptr_t getsockopt(void) { return no_transport(); }
EXPORT intptr_t select(void) { return no_transport(); }
EXPORT intptr_t gethostname(void) { return no_transport(); }
EXPORT intptr_t getaddrinfo(void) { wsa_error=11001; return 11001; }
EXPORT void freeaddrinfo(void) { }
EXPORT intptr_t WSAIoctl(void) { return no_transport(); }
EXPORT intptr_t WSAEventSelect(void) { return no_transport(); }
EXPORT intptr_t WSAAsyncSelect(void) { return no_transport(); }
EXPORT intptr_t WSARecv(void) { return no_transport(); }
EXPORT intptr_t WSASend(void) { return no_transport(); }
EXPORT intptr_t WSAConnect(void) { return no_transport(); }
EXPORT intptr_t WSAGetOverlappedResult(void) { return no_transport(); }
EXPORT intptr_t inet_pton(void) { wsa_error=10022; return -1; }
EXPORT const char *inet_ntop(void) { wsa_error=10022; return 0; }
