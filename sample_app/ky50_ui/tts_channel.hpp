#pragma once
#include <cerrno>
#include <cstdint>
#include <sys/socket.h>

// Private socketpair, one Mandarin phrase per process. After the fixed-size
// phonemes request, control words are negative, PCM chunk sizes positive, EOF zero.
namespace zh {
struct Request { char phones[512]; };
enum : int32_t { Begin=-1, Grant=-2, End=-3, Split=-4 };

inline bool sendBytes(int fd, const void *src, size_t n) {
    auto p=static_cast<const char *>(src);
    while(n) {
        ssize_t rc=send(fd,p,n,MSG_NOSIGNAL);
        if(rc<0 && errno==EINTR) continue;
        if(rc<=0) return false;
        p+=rc;
        n-=rc;
    }
    return true;
}
inline bool receive(int fd, void *dst, size_t n) {
    auto p=static_cast<char *>(dst);
    while(n) {
        ssize_t rc=recv(fd,p,n,0);
        if(rc<0 && errno==EINTR) continue;
        if(rc<=0) return false;
        p+=rc;
        n-=rc;
    }
    return true;
}
inline bool sendWord(int fd, int32_t word) { return sendBytes(fd,&word,sizeof(word)); }
inline bool readWord(int fd, int32_t& word) { return receive(fd,&word,sizeof(word)); }
} // namespace zh
