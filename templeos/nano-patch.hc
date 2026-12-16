// SPDX-License-Identifier: MIT
// TempleOS's command line, typed by templeos/mkstate.sh before it saves the
// machine (each line not starting with // is typed and Enter pressed).
// TempleOS itself is unchanged on its CD; this runs in the saved machine.
//
// 1. AutoComplete off: after every key it searched its whole word list and
//    redrew its window (on the iPod about a second a key, and its memory
//    swapped in and out).
// 2. TempleOS's screen (Adam/Gr/GrScrn.HC: GrUpdateScrn), the same frame:
//    windows, documents, graphics, pointer and menus are drawn by TempleOS
//    as always; its text layer's pixels, its graphics layer merged and the
//    last copy (640 x 480 bytes into the VGA's planes) are QEMU's native
//    code when QEMU has it (templeos/qemu/nano-pv.c, port 0x5F0), the same
//    pixels as TempleOS's own code. Else TempleOS's own frame, with
//    its two loops in faster code (NanoBlot8: 8 pixels at a time, the
//    transparent ones skipped; NanoBlot4: a multiply gathers a plane's 8
//    bits instead of 32 bit tests). TempleOS's profiler, idle: the copy
//    was 79% of the time (DCBlotColor8 alone 64%), the text layer most of
//    the rest.
// 3. The blue background's task list (Adam/WallPaper.HC: each task's
//    memory and, every 32 frames, its callers looked up by name) printed
//    only when some of it shows: hidden behind the windows it was the
//    largest part of what was left of a frame. Its top line (time, frames
//    a second, memory, CPU) is printed every frame as before.
// 4. One terminal, the whole screen (the second, idle one closed): on the
//    iPod's 432 x 240 two side by side were too narrow to read.
// 5. Flood fill (Adam/Gr/GrPrimatives.HC: GrFloodFillRay) took a 29 MB
//    block for its list of rays each time (0x80000 of them), and in this
//    96 MB PC it often found none: an exception in the window manager
//    (OutMem), the window left blank. Sprites fill with it, so most games
//    and the personal menu's pictures stopped there. NanoFFRay is the same
//    fill with a list that starts at 1024 rays and doubles when full.
// 6. Games compiled ahead: on the iPod an #include of a game compiled it
//    for minutes, and at the command line it went on one statement per
//    Enter. Each game here is compiled once, now, in a task of its own
//    without a window ("Games", so their names never meet TempleOS's), its
//    file copied to the RAM drive B: first with its last line, the call
//    that starts it, blanked. Typing the game's name and ; (FlapBat;) or a
//    tap on it in the list (Games;) starts it at once; when it ends the
//    list shows again. Not Talons: its map (1024 x 1024: heights, slopes
//    and panels, 34 MB) is more than this PC has, and TempleOS restarted
//    the PC as it began. On the start screen the list is printed three
//    lines down, where the iPod's view opens (templeos/qemu/nano-ui.c:
//    focus_y, the command line's place in TempleOS's own start).
// 7. The terminal comes back: Shift Esc at its command line (or File,
//    Abort) ended the only one, and left the blue background and Adam's
//    window with the games' compile warnings. When it ends, Adam opens a
//    new terminal, the whole screen, with the list (NanoTermEnd, which
//    the new one gets too). Adam's window is cleared.
// Each function is compiled in Adam, TempleOS's first task, so it lives as
// long as TempleOS. Adam()'s text goes through printf, so a percent sign is
// written %%, and a quote inside it \". NanoJmp puts a jump at the start of
// TempleOS's function.
AutoComplete;
Adam("U0 NanoBlot8(CDC *dc,CDC *img){I64 *s=img->body,*d=dc->body,k=(img->width_internal*img->height)>>3,v,i;U8 *s1,*d1;while(k--){v=*s++;if(v!=-1){if(!(v&0xF0F0F0F0F0F0F0F0))*d=v;else{s1=(s-1)(U8 *);d1=d(U8 *);for(i=0;i<8;i++)if(s1[i]!=0xFF)d1[i]=s1[i];}}d++;}}");
Adam("U0 NanoBlot4(U8 *dst,I64 *img,I64 *c,I64 cnt){I64 i,v,m=0x0101010101010101,g=0x0102040810204080;U8 *p1=dst+cnt,*p2=p1+cnt,*p3=p2+cnt;for(i=0;i<cnt;i++){v=img[i];if(v!=c[i]){c[i]=v;dst[i]=((v&m)*g)>>56;p1[i]=(((v>>1)&m)*g)>>56;p2[i]=(((v>>2)&m)*g)>>56;p3[i]=(((v>>3)&m)*g)>>56;}}}");
Adam("U0 NanoJmp(U8 *f,U8 *t){*(f+1)(I32 *)=t-(f+5);*f=0xE9;}");
Adam("U0 NanoScrnOrig(){CDC *dc;if (!Bt(&sys_run_level,RLf_VGA)) GrUpdateTasks;else {GrUpdateTextBG;GrUpdateTextFG;GrUpdateTasks;DCBlotColor8(gr.dc2,gr.dc);}dc=DCAlias(gr.dc2,Fs);dc->flags|=DCF_ON_TOP;if (gr.fp_final_scrn_update) (*gr.fp_final_scrn_update)(dc);DCDel(dc);if (!Bt(&sys_run_level,RLf_VGA)) GrUpdateTextModeText;else {DCBlotColor4(gr.dc1->body,gr.dc2->body,gr.dc_cache->body,gr.dc2->height*gr.dc2->width_internal>>3);GrUpdateVGAGraphics;}}");
Adam("Bool nano_on=FALSE;");
Adam("U0 NanoScrn(){CDC *dc;if (InU32(0x5F0)!=0x4F4E414E||!Bt(&sys_run_level,RLf_VGA)||gr.scrn_zoom!=1){if (nano_on){nano_on=FALSE;VGAFlush;}NanoScrnOrig;return;}if (!nano_on){nano_on=TRUE;OutU8(0x5FE,3);}OutU32(0x5F0,gr.dc2->body);OutU32(0x5F4,gr.dc->body);if (gr.pan_text_x||gr.pan_text_y||gr.hide_col||gr.hide_row){GrUpdateTextBG;GrUpdateTextFG;}else {OutU32(0x5F8,gr.text_base);OutU32(0x5FC,text.font);OutU8(0x5FE,4+Blink);}GrUpdateTasks;OutU8(0x5FE,1);dc=DCAlias(gr.dc2,Fs);dc->flags|=DCF_ON_TOP;if (gr.fp_final_scrn_update) (*gr.fp_final_scrn_update)(dc);DCDel(dc);OutU8(0x5FE,2);}");
Adam("U0 NanoWallPaper(CTask *_task){I64 i;U16 *p=gr.win_z_buf+TEXT_COLS,z=sys_winmgr_task->win_z_num;CCPU *c;CDateStruct ds;U8 *st;for (i=TEXT_COLS;i<TEXT_ROWS*TEXT_COLS;i++) if (*p++==z) {WallPaper(_task);return;}_task->text_attr=BLUE<<4+WHITE;if (!(winmgr.updates&31)||!*wall->top_line) {Date2Struct(&ds,Now+local_time_offset);i=sys_code_bp->alloced_u8s-sys_code_bp->used_u8s;if (sys_data_bp) i+=sys_data_bp->alloced_u8s-sys_data_bp->used_u8s;StrPrint(wall->top_line,\"%%3tZ %%02d/%%02d %%02d:%%02d:%%02d FPS:%%2tf Mem:%%010X CPU\",ds.day_of_week,\"ST_DAYS_OF_WEEK\",ds.mon,ds.day_of_mon,ds.hour,ds.min,ds.sec,winmgr.fps,i);}TextPrint(Fs,0,0,BLUE<<4+WHITE,wall->top_line);if (scrncast.record) TextPrint(Fs,44-4,0,BLUE<<4+RED,\"*\");for (i=0;i<mp_cnt;i++) {c=&cpu_structs[i];if (i&1) TextPrint(Fs,44+i*2,0,BLUE<<4+WHITE,\"%%2tf\",100.0*(1.0-c->idle_factor));else TextPrint(Fs,44+i*2,0,BLUE<<4+YELLOW,\"%%2tf\",100.0*(1.0-c->idle_factor));}st=ScanCode2KeyName(kbd.last_down_scan_code);TextPrint(Fs,80-18,0,BLUE<<4+YELLOW,\"%%18ts\",st);Free(st);}");
Adam("NanoJmp(&DCBlotColor8,&NanoBlot8);NanoJmp(&DCBlotColor4,&NanoBlot4);NanoJmp(&GrUpdateScrn,&NanoScrn);gr.fp_wall_paper=&NanoWallPaper;");
U0 NanoOne(){CTask *t=adam_task->next_child_task;while(t!=(&adam_task->next_child_task)(U8 *)-offset(CTask.next_sibling_task)){if(t!=Fs&&!StrCmp(t->task_title,"Unnamed Task")){Kill(t);return;}t=t->next_sibling_task;}}
Adam("I64 NanoFFRay(CDC *dc,I64 x,I64 y,I64 z,I32 *db){I64 res=0,n=0x400,i=0;CFFRay *s=MAlloc(sizeof(CFFRay)*n),*f,*t;s->x=x;s->y=y;s->state=0;do {f=&s[i];switch (f->state) {case 0:f->state++;res+=f->ray_len=GrRayLen(dc,&f->x,f->y,z,db);f->y--;f->j=f->ray_len;f->x1=f->x;break;case 1:case 4:if (f->j>0) {f->state++;if (f->ray_len2=GrRayLenMinus(dc,f->x1,f->y)) {if (i+1>=n) {t=MAlloc(sizeof(CFFRay)*n*2);MemCpy(t,s,sizeof(CFFRay)*n);Free(s);s=t;n*=2;f=&s[i];}s[i+1].x=f->x1;s[i+1].y=f->y;s[i+1].state=0;i++;}} else f->state+=2;break;case 2:case 5:f->state--;f->j-=f->ray_len2+1;f->x1-=f->ray_len2+1;break;case 3:f->state++;f->y+=2;f->j=f->ray_len;f->x1=f->x;break;case 6:i--;break;}} while (i>=0);Free(s);return res;}");
Adam("NanoJmp(&GrFloodFillRay,&NanoFFRay);");
Adam("U0 NanoGamesStart(I64){Fs->win_inhibit=WIG_USER_TASK_DFT;DocTermNew;SrvTaskCont;}");
Adam("CTask *nano_games=Spawn(&NanoGamesStart,NULL,\"Games\",,adam_task);");
Adam("U0 NanoInc(U8 *file){U8 *st=MStrPrint(\"#include \\\"%%s\\\";\",file);TaskWait(nano_games);JobResGet(TaskExe(nano_games,Fs,st,1<<JOBf_WAKE_MASTER));Free(st);}");
Adam("U0 NanoGame(U8 *name){I64 size,n=StrLen(name);U8 *src=MStrPrint(\"::/Demo/Games/%%s.HC.Z\",name),*dst=MStrPrint(\"B:/%%s.HC\",name),*buf=FileRead(src,&size),*p=buf,*last=NULL;while (p=StrFind(name,p)) {if (p>buf&&*(p-1)=='\n'&&p[n]==';') last=p;p++;}if (last) MemSet(last,' ',n+1);FileWrite(dst,buf,size);Free(buf);NanoInc(dst);Free(src);Free(dst);}");
Adam("U0 NanoLink(U8 *g){\"%%cMA,\\\"%%s\\\",LM=\\\"%%s;\\\\n\\\"%%c \",36,g,g,36;}");
Adam("U0 Games(){\"Games: tap one, or type its name and ;\n\";NanoLink(\"FlapBat\");NanoLink(\"Varoom\");NanoLink(\"CastleFrankenstein\");NanoLink(\"BlackDiamond\");\"\n\";NanoLink(\"Titanium\");NanoLink(\"FlatTops\");NanoLink(\"BomberGolf\");NanoLink(\"RawHide\");NanoLink(\"Wenceslas\");\"\n\";NanoLink(\"BattleLines\");NanoLink(\"ZoneOut\");NanoLink(\"Whap\");NanoLink(\"KeepAway\");NanoLink(\"XCaliber\");\"\n\";}");
Adam("U0 NanoGo(U8 *name){CHashFun *f=HashFind(name,nano_games->hash_table,HTT_FUN);if (f) Call(f->exe_addr);\"\n\";Games;}");
NanoGame("FlapBat");NanoGame("BlackDiamond");NanoGame("Varoom");NanoGame("CastleFrankenstein");
NanoGame("FlatTops");NanoGame("BomberGolf");NanoGame("RawHide");NanoGame("Wenceslas");NanoGame("BattleLines");
NanoGame("ZoneOut");NanoGame("Whap");
NanoInc("::/Apps/Titanium/Load");NanoInc("::/Apps/KeepAway/Load");NanoInc("::/Apps/X-Caliber/Load");Cd("::/Home");
Adam("U0 FlapBat(){NanoGo(\"FlapBat\");}U0 BlackDiamond(){NanoGo(\"BlackDiamond\");}U0 Varoom(){NanoGo(\"Varoom\");}U0 CastleFrankenstein(){NanoGo(\"CastleFrankenstein\");}");
Adam("U0 FlatTops(){NanoGo(\"FlatTops\");}U0 BomberGolf(){NanoGo(\"BomberGolf\");}U0 RawHide(){NanoGo(\"RawHide\");}U0 Wenceslas(){NanoGo(\"Wenceslas\");}U0 BattleLines(){NanoGo(\"BattleLines\");}");
Adam("U0 ZoneOut(){NanoGo(\"ZoneOut\");}U0 Whap(){NanoGo(\"Whap\");}U0 Titanium(){NanoGo(\"Titanium\");}U0 KeepAway(){NanoGo(\"KeepAway\");}U0 XCaliber(){NanoGo(\"XCaliber\");}");
Adam("U0 NanoTermEnd(){TaskExe(adam_task,NULL,\"User(\\\"Fs->task_end_cb=&NanoTermEnd;WinMax;Games;\\\\n\\\");\",1<<JOBf_FREE_ON_COMPLETE);Exit;}");
Adam("DocClear;");Fs->task_end_cb=&NanoTermEnd;NanoOne;WinMax;DocClear;Type("::/Doc/Start.DD");"\n\n\n";Games;
