#define _GNU_SOURCE
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/auxv.h>
#include <unistd.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

typedef double bench(unsigned long,unsigned long);
extern bench one_tile, eight_tiles, with_readback;
static void control(int fd, unsigned long op) {
    if(ioctl(fd,op,0)<0){perror("PMU ioctl");exit(2);}
}
int main(void){
    const unsigned long features=(1ul<<23)|(1ul<<25);
    if((getauxval(AT_HWCAP2)&features)!=features || (prctl(64)&65535)!=64){
        fputs("Requires FP64 SME and 512-bit SVL\n", stderr); return 2;
    }
    struct perf_event_attr attr={.type=PERF_TYPE_HARDWARE,.size=sizeof(attr),
        .config=PERF_COUNT_HW_CPU_CYCLES,.disabled=1,.pinned=1,
        .exclude_kernel=1,.exclude_hv=1,
        .read_format=PERF_FORMAT_TOTAL_TIME_ENABLED|PERF_FORMAT_TOTAL_TIME_RUNNING};
    int fd=syscall(SYS_perf_event_open,&attr,0,-1,-1,0);
    if(fd<0){perror("perf_event_open cycles:u");return 2;}
    const int groups=32768, count=groups*64;
    bench *func[]={one_tile,eight_tiles,with_readback};
    const char *names[]={"one_tile","eight_tiles","readback"};
    uint64_t prev_enabled=0,prev_running=0;
    puts("round,mask,loop,fmopa,cycles,enabled_ns,running_ns,checksum");
    for(int r=-1;r<31;r++){
        for(int j=0;j<6;j++){
            int mode=(j+r+6)%6, mask=mode/3, k=mode%3;
            control(fd,PERF_EVENT_IOC_RESET);
            control(fd,PERF_EVENT_IOC_ENABLE);
            double result=func[k](groups,mask);
            control(fd,PERF_EVENT_IOC_DISABLE);
            uint64_t v[3];
            if(read(fd,v,sizeof(v))!=sizeof(v)){perror("PMU read");return 3;}
            uint64_t enabled=v[1]-prev_enabled, running=v[2]-prev_running;
            prev_enabled=v[1];prev_running=v[2];
            double expected=k==0?count:k==1?count/8:ldexp(exp((count-1)*log1p(0x1p-20)),-20);
            if(!running || !v[0] || running!=enabled || !isfinite(result) ||
                fabs(result-expected)>1e-10*fabs(expected)){
                fprintf(stderr,"Invalid sample %s mask=%d result=%.17g expected=%.17g cycles=%"PRIu64" running=%"PRIu64"/%"PRIu64"\n",names[k],mask,result,expected,v[0],running,enabled);return 4;
            }
            if(r>=0) printf("%d,%s,%s,%d,%"PRIu64",%"PRIu64",%"PRIu64",%.17g\n",
                r+1,mask?"8x1":"8x8",names[k],count,v[0],enabled,running,result);
        }
    }
    close(fd);
    return fflush(stdout)!=0;
}
