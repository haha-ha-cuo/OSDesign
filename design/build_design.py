from pathlib import Path
from html import escape
import json

OUT=Path(__file__).resolve().parent
BG='#101010'; PANEL='#151515'; LINE='#353535'; TEXT='#E8E8E8'; MUTED='#969696'
ACCENT='#96B9FF'; RED='#D98989'; CYAN=TEXT; GREEN=ACCENT; AMBER=MUTED; BLUE=TEXT
screens=[]
class Screen:
 def rect(self,x,y,w,h,c,stroke=None):
  self.parts.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{c}"'+(f' stroke="{stroke}"' if stroke else '')+'/>')
 def text(self,x,y,s,c=TEXT,size=16,bold=False):
  self.parts.append(f'<text xml:space="preserve" x="{x}" y="{y}" fill="{c}" font-size="{size}" font-weight="{700 if bold else 400}" font-family="Menlo, Consolas, monospace, PingFang SC, Noto Sans CJK SC">{escape(str(s))}</text>')
 def line(self,x,y,x2,y2,c=LINE):self.parts.append(f'<path d="M{x} {y} H{x2}" stroke="{c}"/>' if y==y2 else f'<path d="M{x} {y} L{x2} {y2}" stroke="{c}"/>')
 def panel(self,x,y,w,h,title,focus=False):
  self.rect(x,y,w,h,PANEL,LINE);self.text(x+16,y+27,title,TEXT,16,True);self.line(x+1,y+40,x+w-1,y+40)
 def lines(self,x,y,ls,c=TEXT,step=30,size=16):
  for i,s in enumerate(ls):self.text(x,y+i*step,s,c,size)
 def table(self,x,y,width,headers,rows,col,selected=-1):
  self.rect(x,y,width,30,'#242424')
  for h,dx in zip(headers,col):self.text(x+dx,y+21,h,MUTED,14)
  for i,row in enumerate(rows):
   yy=y+30+i*36
   if i==selected:self.rect(x,yy,width,36,'#303030');self.rect(x,yy,3,36,ACCENT)
   elif i%2==0:self.rect(x,yy,width,36,'#1B1B1B')
   for s,dx in zip(row,col):
    c=CYAN if i==selected else TEXT
    if str(s) in ['RUNNING','SAFE','READY','PASS']:c=GREEN
    if str(s) in ['BLOCKED','WouldBlock','UNSAFE']:c=AMBER
    self.text(x+dx,yy+24,s,c,14)
 def bar(self,x,y,w,f,label,color=CYAN):
  self.text(x,y,label,MUTED,14)
  for i in range(32):self.rect(x+i*w/32,y+12,w/32-3,12,color if i/32<f else '#303030')
 def save(self):
  body=''.join(self.parts); name=f'{self.num:02d}-{self.title.split(" / ")[0]}.svg'
  svg=f'<svg xmlns="http://www.w3.org/2000/svg" width="1440" height="900" viewBox="0 0 1440 900"><title>{escape(self.title)}</title>{body}</svg>'
  (OUT/name).write_text(svg);screens.append((name,self.title,body));return self

class Desktop(Screen):
 def __init__(self,num,title,tab):
  self.num=num;self.title=title;self.parts=[]
  self.rect(0,0,1440,900,BG)
  for i,label in enumerate(['1 活动监视器','2 文件资源管理器','3 终端']):
   x=24+i*240
   if i==tab:self.rect(x,12,224,36,'#242424');self.rect(x,49,224,2,ACCENT)
   self.text(x+14,36,label,CYAN if i==tab else MUTED,16,i==tab)
  self.line(24,64,1416,64)

s=Desktop(1,'活动监视器',0)
s.parts.append('<g transform="translate(0,-48)">')
s.panel(24,128,688,210,'CPU')
s.text(42,211,'76%',TEXT,36,True)
for y,v in [(181,'100'),(236,'50'),(291,'0')]:
 s.text(146,y+4,v,MUTED,11)
vals=[20,24,20,27,30,55,69,72,60,59,65,90,95,80,70,71,43,25,18,24,46,69,72,80,95,87,78,66,71,73,76]
for col in range(24):
 s.line(181+col*22,181,181+col*22,291,'#2D2D2D')
for row in range(6):
 s.line(181,181+row*22,687,181+row*22,'#2D2D2D')
points=' '.join(f'{181+i*506/(len(vals)-1):.1f},{291-v*1.1:.1f}' for i,v in enumerate(vals))
s.parts.append(f'<polyline points="{points}" stroke="{GREEN}" stroke-width="2" fill="none"/>')
s.text(181,315,'-60t',MUTED,12);s.text(420,315,'-30t',MUTED,12);s.text(650,315,'现在',MUTED,12)
s.panel(728,128,688,210,'内存')
s.text(748,232,'62.5%',BLUE,44,True)
for i in range(32):
 s.rect(748+i*20,269,17,24,BLUE if i<20 else '#303030')
s.panel(24,354,1392,272,'进程',True)
s.text(1100,382,'[/ 搜索名称或 PID]   [PID ↑]',MUTED,14)
s.table(36,405,1368,['PID','进程名称','状态','CPU %','CPU(t)','内存','PC','程序路径','等待原因'],[
 ['101','producer','等待','0.0','18','128','00','/examples/producer.txt','信号量 empty'],
 ['102','consumer','运行','52.4','22','192','02','/examples/consumer.txt','—'],
 ['103','worker_a','就绪','14.3','6','128','04','/examples/worker_a.txt','—'],
 ['104','worker_b','就绪','9.5','4','128','03','/examples/worker_b.txt','—'],
 ['105','logger','挂起','0.0','0','64','00','/examples/logger.txt','用户挂起']],[12,82,240,340,450,560,670,760,1080],0)
for i,(label,path,color) in enumerate([
 ('新建进程','M8 0 V16 M0 8 H16',ACCENT),
 ('挂起','M4 0 V16 M12 0 V16',CYAN),
 ('唤醒','M2 0 L15 8 L2 16 Z',CYAN),
 ('结束进程','M1 1 H15 V15 H1 Z',RED),
]):
 x=100+i*48
 s.parts.append(f'<g role="button" aria-label="{label}"><title>{label}</title>')
 s.rect(x,360,32,28,'#292929')
 s.parts.append(f'<path transform="translate({x+8},366)" d="{path}" stroke="{color}" stroke-width="2" fill="none"/></g>')
s.line(296,362,296,386,LINE)
for i,(label,path) in enumerate([
 ('继续运行整个模拟系统','M8 0 A8 8 0 1 0 8 16 A8 8 0 1 0 8 0 M6 4 L12 8 L6 12 Z'),
 ('单步推进一个 tick','M8 0 V14 M2 8 L8 14 L14 8'),
]):
 x=316+i*48
 s.parts.append(f'<g role="button" aria-label="{label}"><title>{label}</title>')
 s.rect(x,360,32,28,'#292929')
 s.parts.append(f'<path transform="translate({x+8},366)" d="{path}" stroke="{TEXT}" stroke-width="1.5" fill="none"/></g>')
s.panel(24,642,1392,286,'log');s.lines(44,703,['083  producer  P(empty) → 等待；缓冲区已满','084  consumer  READY → RUNNING；准备读取 buffer_0'],step=31,size=14)
s.parts.append('</g>');s.save()

s=Desktop(2,'文件资源管理器',1)
s.panel(24,80,248,714,'位置')
s.lines(44,148,['/','  examples','  home','    student','  logs'],step=38,size=16)
s.rect(36,164,224,34,'#303030');s.rect(36,164,3,34,ACCENT);s.text(58,187,'examples',CYAN,16)
s.line(44,348,252,348);s.text(44,381,'模拟磁盘',TEXT,15);s.bar(44,427,204,.375,'3 KiB / 8 KiB',BLUE);s.lines(44,501,['24 / 64 块已用','每块 128 B','剩余 5 KiB'],step=30,size=14)
s.panel(288,80,696,714,'examples / 5 个项目',True)
s.table(300,134,672,['名称','类型','大小'],[['../','目录','—'],['consumer.txt','程序','192 B'],['producer.txt','程序','176 B'],['fcfs_cpu.txt','程序','96 B'],['fcfs_io.txt','程序','112 B'],['README.txt','文本','384 B']],[12,390,550],2)
s.text(308,739,'已选中 producer.txt',MUTED,14);s.text(308,775,'[ 新建文件 ]  [ 新建目录 ]  [ 运行程序 ]  [ 编辑 ]  [ 更多… ]',CYAN,16)
s.panel(1000,80,416,714,'预览 / producer.txt')
s.text(1020,148,'程序文件',MUTED,15)
s.lines(1020,199,['01  P 2','02  P 0','03  WRITE 0 11','04  V 0','05  V 1','06  JUMP 0'],step=36,size=17)
s.line(1020,433,1396,433)
for i,(label,value) in enumerate([
 ('路径','/examples/producer.txt'),
 ('文件大小','176 B'),
 ('占用块','[8, 9]'),
 ('访问方式','读写'),
]):
 y=470+i*34
 s.text(1020,y,label,MUTED,14)
 s.text(1084,y,'：',MUTED,14)
 s.text(1106,y,value,TEXT,13)
s.text(1020,714,'[ 在终端打开此目录 ]',CYAN,15);s.text(1020,752,'[ 运行并查看进程 → ]',CYAN,15);s.save()

s=Desktop(3,'终端',2)
s.text(24,103,'student@os ~ % ',TEXT,20)
s.rect(205,84,1,24,TEXT)
s.save()

parts=[f'<rect width="1488" height="3020" fill="{BG}"/>']
parts.append(f'<text x="24" y="53" fill="{CYAN}" font-family="monospace" font-size="26">OSDesign / THREE WORKSPACES</text>')
parts.append(f'<text x="24" y="91" fill="{MUTED}" font-family="sans-serif" font-size="18">运行程序 → 观察进程 → 输入命令；同一个系统，三个工作入口。</text>')
for i,(_,title,body) in enumerate(screens):
 y=155+i*950
 parts.append(f'<text x="24" y="{y-15}" fill="{TEXT}" font-family="sans-serif" font-size="18">0{i+1} / {title}</text><g transform="translate(24,{y})">{body}</g>')
(OUT/'OSDesign-TUI-atlas.svg').write_text('<svg xmlns="http://www.w3.org/2000/svg" width="1488" height="3020" viewBox="0 0 1488 3020">'+''.join(parts)+'</svg>')
links=''.join(f'<button onclick="show({i})">{t}</button>' for i,(_,t,_) in enumerate(screens))
data=json.dumps([n for n,_,_ in screens],ensure_ascii=False)
(OUT/'index.html').write_text('''<!doctype html><html lang="zh-CN"><meta charset="utf-8"><title>OSDesign 三界面设计</title><style>*{box-sizing:border-box}body{margin:0;background:#101010;color:#e8e8e8;font:14px monospace}header{padding:20px 28px;border-bottom:1px solid #353535;display:flex;align-items:center;gap:18px}nav{display:flex;gap:12px;margin-left:auto}button{padding:10px 18px;background:transparent;border:1px solid #353535;color:#969696;cursor:pointer}button.active{color:#96b9ff;border-color:#96b9ff;background:#242424}main{max-width:1496px;margin:auto;padding:28px}img{width:100%;border:1px solid #353535}p{color:#969696}a{color:#96b9ff}</style><header><b>OSDesign / 三个工作入口</b><nav>'''+links+'''</nav></header><main><img id="screen" alt="OSDesign 终端界面设计"><p>FTXUI 设计稿 · 示例数据 · <a href="OSDesign-TUI-atlas.svg">完整 SVG 图谱</a></p></main><script>const files='''+data+''';function show(i){document.getElementById('screen').src=files[i];document.querySelectorAll('button').forEach((b,j)=>b.classList.toggle('active',j===i))}show(0);window.addEventListener('keydown',e=>{if(['1','2','3'].includes(e.key))show(Number(e.key)-1)})</script></html>''')
print('Generated 3 screens, atlas and preview')

