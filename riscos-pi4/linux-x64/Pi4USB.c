// SPDX-License-Identifier: GPL-2.0-or-later
// Pi4USB: a small RISC OS Wimp task for the Windows FAT32 HostFS shares.
// No raw devices or Windows pathnames are presented to the guest.
typedef unsigned int u32;
typedef struct { int r[10]; } Regs;
typedef struct {
    int icon;
    char name[48], text[16], path[96], sprite[24];
} Drive;
static Drive drives[4];
static int event[64], menu[37], messages[3];
static char names[1024], chosen[48], size_text[36], free_text[36];
static const char base[]="HostFS::HostFS.$.Pi4USB";
static const char title[]="Pi4 USB";

extern int *call(int swi, Regs *r);
extern void begin(void);
__asm__(".syntax unified\n.arm\n"
        ".section .entry,\"ax\",%progbits\n.global _start\n_start:\n"
        "ldr sp, =0xf800\nldr r0, =__bss_start__\nldr r1, =__bss_end__\n"
        "mov r2, #0\n1: cmp r0,r1\nstrlo r2,[r0],#4\nblo 1b\n"
        "bl begin\nswi 0x11\n.ltorg\n"
        ".text\n.global call\ncall:\n"
        "push {r4-r11,lr}\nmov r12,r0\npush {r1}\nldm r1,{r0-r9}\n"
        "swi 0x20071\npop {r12}\nstm r12,{r0-r9}\nmovvc r0,#0\npop {r4-r11,pc}\n");

static char *copy(char *to,const char *from) {
    while (*from) *to++=*from++;
    *to=0;
    return to;
}
static int same(const char *a,const char *b) {
    while (*a && *a==*b) {a++;b++;}
    return *a==*b;
}
static void report(int *error) {
    if (error) {
        Regs r;
        r.r[0]=(int)error; r.r[1]=1; r.r[2]=(int)title;
        call(0x600df,&r);
    }
}
static void cli(const char *cmd,const Drive *d) {
    char line[144];
    Regs r;
    copy(copy(line,cmd),d->path);
    r.r[0]=(int)line;
    report(call(0x20005,&r));
}
static void remove_icon(Drive *d) {
    Regs r;
    int data[2]={-2,d->icon};
    if(d->icon>=0) {
        r.r[1]=(int)data;
        call(0x600c4,&r);
    }
    d->icon=-1;d->name[0]=0;
}
static void create_icon(Drive *d,const char *name) {
    Regs r;
    int i=0, line[9];
    copy(d->name,name);
    copy(copy(copy(d->path,base),"."),name);
    while(name[i]) i++;
    // The final dash and nonce distinguish old Filer windows after reinsertion.
    if(i>9 && name[i-9]=='-')i-=9;
    if(i>11)i=11;
    int width=i*16;
    d->text[i]=0;
    while(i>0) {i--;d->text[i]=name[i];}
    const char *sprites[]={"usbdisc","drive_usb","usbdrive","harddisc"};
    int height=50;
    for(int k=0;k<4;k++) {
        r.r[0]=40;r.r[2]=(int)sprites[k];
        if(!call(0x600e9,&r)) {
            int pixels=r.r[4];
            r.r[0]=r.r[6];r.r[1]=5;
            if(!call(0x20035,&r) && (unsigned)r.r[2]<4)
                height=pixels<<r.r[2];
            copy(copy(d->sprite,"S"),sprites[k]);
            break;
        }
    }
    if(!d->sprite[0])copy(d->sprite,"Sharddisc");
    line[0]=-6;line[1]=0;line[2]=-16;
    line[3]=width<76?76:width;line[4]=height+20;
    line[5]=0x1700310b;
    line[6]=(int)d->text;line[7]=(int)d->sprite;line[8]=sizeof(d->text);
    r.r[0]=0x6e000000;r.r[1]=(int)line;
    if(!call(0x600c2,&r)) d->icon=r.r[0];
    else d->name[0]=0;
}
static void refresh(void) {
    Regs r;
    char *entries[4];
    int used=0;
    r.r[0]=9;r.r[1]=(int)base;r.r[2]=(int)names;r.r[3]=4;
    r.r[4]=0;r.r[5]=sizeof(names);r.r[6]=0;
    names[0]=0;
    if(!call(0x2000c,&r)) {
        char *p=names;
        for(int k=0;k<r.r[3] && k<4;k++) {
            char *start=p;
            while(*p && p-start<47) p++;
            if(*p || p-start<10) break;
            entries[used++]=start;p++;
        }
    }
    for(int i=0;i<4;i++) {
        Drive *d=&drives[i];
        if(d->icon<0)continue;
        int found=0;
        for(int j=0;j<used;j++) if(entries[j] && same(entries[j],d->name)) {
            entries[j]=0;found=1;break;
        }
        if(!found)remove_icon(d);
    }
    for(int j=0;j<used;j++) if(entries[j]) {
        for(int i=0;i<4;i++) if(drives[i].icon<0) {
            create_icon(&drives[i],entries[j]);break;
        }
    }
}
static Drive *by_icon(int window,int icon) {
    if(window==-2 && icon>=0)
        for(int i=0;i<4;i++) if(drives[i].icon==icon)return &drives[i];
    return 0;
}
static void capacity(char *text,u32 hi,u32 lo,const char *suffix) {
    u32 mb=(hi<<12)|(lo>>20);
    char n[12];
    unsigned i=0;
    do {
        n[i++]='0'+mb%10;
        mb/=10;
    } while(mb);
    while(i) *text++=n[--i];
    copy(text,suffix);
}
static void menu_label(int offset,char *text) {
    menu[offset]=0;menu[offset+1]=-1;menu[offset+2]=0x07400121;
    menu[offset+3]=(int)text;menu[offset+4]=-1;menu[offset+5]=36;
}
// The protocol signature identifies the virtual index, including with no
// sticks connected. A real directory with a similar name is never used.
static int status(const char *alias) {
    char path[96];
    Regs r;
    copy(copy(copy(path,base),".Status_"),alias);
    r.r[0]=5;r.r[1]=(int)path;
    if(call(0x20008,&r) || r.r[0]!=1 || r.r[2]!=0x34555342)return -1;
    return r.r[3];
}
static void show_menu(Drive *d,int x) {
    Regs r;
    int mode=status(d->name);
    if(mode!=1 && mode!=2)return;
    copy(chosen,d->name);
    for(int i=0;i<37;i++)menu[i]=0;
    copy((char *)menu,d->text);
    menu[3]=0x00070207;menu[4]=312;menu[5]=44;
    r.r[0]=55;r.r[1]=(int)d->path;
    if(!call(0x20029,&r)) {
        capacity(size_text,r.r[4],r.r[3]," MiB total");
        capacity(free_text,r.r[1],r.r[0]," MiB free");
    } else {
        copy(size_text,"FAT32");copy(free_text,"Space unavailable");
    }
    menu_label(7,mode==2?"Read/write":"Read-only");
    menu_label(13,size_text);menu_label(19,free_text);
    menu[19]=2;
    menu[26]=-1;menu[27]=0x07000021;copy((char *)&menu[28],"Open");
    menu[31]=128;menu[32]=-1;menu[33]=0x07000021;copy((char *)&menu[34],"Dismount");
    r.r[1]=(int)menu;r.r[2]=x-80;r.r[3]=336;
    call(0x600d4,&r);
}
static void selected(void) {
    Regs r;
    for(int i=0;i<4;i++) {
        Drive *d=&drives[i];
        if(d->icon<0 || !same(chosen,d->name))continue;
        if(event[0]==3)cli("Filer_OpenDir ",d);
        if(event[0]==4 && status(d->name)>0) {
            // The engine treats this operation on a virtual mount only as
            // a dismount. It refuses it if the drive still has open files.
            r.r[0]=6;r.r[1]=(int)d->path;
            int *err=call(0x20008,&r);
            if(err)report(err);
            else {cli("Filer_CloseDir ",d);remove_icon(d);}
        }
    }
    chosen[0]=0;
}
static void drop(Drive *d) {
    Regs r;
    char *end;
    if(event[4]==1) {
        char leaf[128],*source=(char *)&event[11];
        int n=0;
        while(n<127 && source[n]>=32) {leaf[n]=source[n];n++;}
        if(n==127 || n==0)return;
        leaf[n]=0;
        end=copy(copy(copy(source,d->path),"."),leaf);
        event[3]=event[2]; event[4]=2; event[9]=-1;
    } else if(!event[3]) {
        event[4]=0x408;
        end=copy((char *)&event[5],d->path);
    } else {
        event[3]=event[2];event[4]=4;
        end=(char *)event+event[0]-1;
    }
    event[0]=(int)(end-(char *)event+4)&~3;
    r.r[0]=17;r.r[1]=(int)event;r.r[2]=event[1];call(0x600e7,&r);
}
static u32 now(void) {
    Regs r;call(0x20042,&r);return r.r[0];
}
void begin(void) {
    Regs r;
    // No background task for profiles that don't have direct USB enabled.
    if(status("")!=0)return;
    messages[0]=1;messages[1]=3;messages[2]=0;
    r.r[0]=310;r.r[1]=0x4b534154;r.r[2]=(int)title;r.r[3]=(int)messages;
    if(call(0x600c0,&r))return;
    int handle=r.r[1];
    for(int i=0;i<4;i++)drives[i].icon=-1;
    u32 deadline=now();
    for(;;) {
        if((int)(now()-deadline)>=0) {refresh();deadline=now()+150;}
        r.r[0]=0x30;r.r[1]=(int)event;r.r[2]=deadline;r.r[3]=0;
        if(call(0x600e1,&r))break;
        int reason=r.r[0];
        if(reason==6) {
            Drive *d=by_icon(event[3],event[4]);
            if(d && (event[2]&2))show_menu(d,event[0]);
            else if(d && (event[2]&5))cli("Filer_OpenDir ",d);
        }else if(reason==9)selected();
        else if(reason==17 || reason==18) {
            if(event[4]==0)break;
            Drive *d=by_icon(event[5],event[6]);
            if(d && (event[4]==1 || event[4]==3))drop(d);
        }
    }
    r.r[0]=handle;r.r[1]=0x4b534154;call(0x600dd,&r);
}
