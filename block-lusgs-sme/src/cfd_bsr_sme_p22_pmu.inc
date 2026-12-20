// Diagnostic builds only. One group per thread. Each boundary has an
// independent delta, including an empty delta for the cost of sampling.
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
static _Thread_local struct {
    int fd[6];
    uint64_t last[9], time, total[11][9], calls[11];
} p22pm;
static void p22_mark(int id)
{
    uint64_t v[9], end=read_cntvct();
    if (read(p22pm.fd[0],v,sizeof(v))!=sizeof(v) || v[0]!=6 || v[1]!=v[2]) {
        fprintf(stderr,"Incomplete PMU group\n");
        exit(2);
    }
    if (id>=0) {
        ++p22pm.calls[id];
        p22pm.total[id][0]+=end-p22pm.time;
        for (int k=1;k<9;++k) p22pm.total[id][k]+=v[k]-p22pm.last[k];
    }
    memcpy(p22pm.last,v,sizeof(v));
    p22pm.time=read_cntvct();
}
static void p22_open(void)
{
    static const unsigned events[]={PERF_COUNT_HW_CPU_CYCLES,PERF_COUNT_HW_INSTRUCTIONS,
        P22_PMU==1?0x23:0x05,P22_PMU==1?0x24:0x10,0x03,0x17};
    memset(&p22pm,0,sizeof(p22pm));
    for (int k=0;k<6;++k) {
        struct perf_event_attr a={.size=sizeof(a),.type=k<2?PERF_TYPE_HARDWARE:PERF_TYPE_RAW,
            .config=events[k],.disabled=!k,.pinned=!k,.exclude_kernel=1,.exclude_hv=1,
            .read_format=PERF_FORMAT_GROUP|PERF_FORMAT_TOTAL_TIME_ENABLED|PERF_FORMAT_TOTAL_TIME_RUNNING};
        p22pm.fd[k]=syscall(SYS_perf_event_open,&a,0,-1,k?p22pm.fd[0]:-1,0);
        if (p22pm.fd[k]<0) {perror("perf_event_open");exit(2);}
    }
    if (ioctl(p22pm.fd[0],PERF_EVENT_IOC_ENABLE,PERF_IOC_FLAG_GROUP)) exit(2);
    p22_mark(-1);
    for (int j=0;j<100;++j) p22_mark(10);
}
static void p22_close(void)
{
    const char *labels[]={"inv","tail","xfm","F1","B1","F2","B2","F3","B3","check","empty"};
    for(int k=5;k>=0;--k) close(p22pm.fd[k]);
    for(int j=0;j<11;++j) {
        printf("P22_PMU stage=%s calls=%lu ns=%.0f",labels[j],p22pm.calls[j],
               p22pm.total[j][0]*cntvct_tick_ns());
        const char *names[]={"","enabled","running","cycles","inst",P22_PMU==1?"front":"dtlb",
                             P22_PMU==1?"back":"br","l1","l2"};
        for(int k=1;k<9;++k) printf(" %s=%lu",names[k],p22pm.total[j][k]);
        putchar('\n');
    }
}
