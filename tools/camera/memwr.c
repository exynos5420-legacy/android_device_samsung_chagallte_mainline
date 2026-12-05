/* memwr <addr> <val> (writes val, prints readback) memrd <hexaddr> [count]: read 32-bit words via /dev/mem (uncached). Freestanding ARM. */
typedef unsigned int u32;
static long sc6(long n,long a,long b,long c,long d,long e,long f){register long r7 __asm__("r7")=n;register long r0 __asm__("r0")=a;register long r1 __asm__("r1")=b;register long r2 __asm__("r2")=c;register long r3 __asm__("r3")=d;register long r4 __asm__("r4")=e;register long r5 __asm__("r5")=f;__asm__ volatile("svc 0":"+r"(r0):"r"(r7),"r"(r1),"r"(r2),"r"(r3),"r"(r4),"r"(r5):"memory");return r0;}
static void out(const char*s){long n=0;while(s[n])n++;sc6(4,1,(long)s,n,0,0,0);}
static void hx(u32 v){char b[9];int i;for(i=7;i>=0;i--){b[i]="0123456789abcdef"[v&15];v>>=4;}b[8]=0;out(b);}
static u32 ph(const char*s){u32 v=0;if(s[0]=='0'&&(s[1]=='x'||s[1]=='X'))s+=2;for(;*s;s++){int c=*s;v=v*16+(c<='9'?c-'0':(c|32)-'a'+10);}return v;}
void cmain(int argc,char**argv){u32 a=ph(argv[1]),n=argc>2?ph(argv[2]):1,i;long fd=sc6(322,-100,(long)"/dev/mem",0x101002,0,0,0);
 volatile u32*p=(volatile u32*)sc6(192,0,0x2000,3,1,fd,a>>12);if((long)p<0&&(long)p>-4096){out("mmap fail\n");sc6(1,1,0,0,0,0,0);}
 p=(volatile u32*)((char*)p+(a&0xfff));p[0]=n;hx(a);out(" <= ");hx(p[0]);out("\n");sc6(1,0,0,0,0,0,0);}
__attribute__((naked)) void _start(void){__asm__ volatile("ldr r0,[sp]\n add r1,sp,#4\n bl cmain\n");}
