#include "ky50TemplateStage.h"
#include <cassert>
#include <vector>
#include <sys/stat.h>
#include <sys/wait.h>
#include <cstdlib>

static void replace_byte(const std::string &path,char c)
{
    int fd=open(path.c_str(),O_RDWR|O_CREAT,0600);
    assert(fd>=0&&!ftruncate(fd,65536));
    assert(pwrite(fd,&c,1,16384)==1&&!close(fd));
}
static char read_byte(const std::string &path)
{
    char c;
    int fd=open(path.c_str(),O_RDONLY);
    assert(fd>=0&&lseek(fd,0,SEEK_END)==65536);
    assert(pread(fd,&c,1,16384)==1&&!close(fd));
    return c;
}
int main()
{
    char root[]="/tmp/ky-stage-XXXXXX";assert(mkdtemp(root));
    const std::string live=std::string(root)+"/template.bin";
    std::string path=live;
    std::vector<int> index{1,2};
    ky50::TemplateStage<decltype(index)> stage;
    replace_byte(live,'A');
    pid_t pid=fork();assert(pid>=0);
    if(!pid){
        assert(!stage.apply(0,path,index));
        replace_byte(path,'B');
        _exit(0);  // simulate interruption during collection
    }
    int status;
    assert(waitpid(pid,&status,0)==pid&&WIFEXITED(status)&&!WEXITSTATUS(status));
    assert(read_byte(live)=='A'&&read_byte(live+".ky50-next")=='B');
    assert(!stage.apply(3,path,index)&&access((live+".ky50-next").c_str(),F_OK));
    for(int op:{1,2}){
        assert(!stage.apply(0,path,index));
        assert(stage.apply(0,path,index)<0);
        assert(read_byte(path)=='A');
        struct stat st;
        assert(!stat(path.c_str(),&st)&&st.st_blocks*512<st.st_size);
        index.pop_back();replace_byte(path,'C');
        assert(read_byte(live)=='A');
        assert(!stage.apply(op,path,index)&&path==live);
        assert(index.size()==(op==1?2u:1u));
        assert(read_byte(live)==(op==1?'A':'C'));
    }
    assert(!unlink(live.c_str())&&!rmdir(root));
    puts("PASS interrupted stage cleanup, sparse copy, abort, atomic replacement, index rollback");
}
