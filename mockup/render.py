"""480x320 mockups, minimalist ESPN/MLB-app style. Coordinates mirror src/ui.h.
Fonts: Liberation Sans Bold stands in for the firmware's FreeSansBold (both Helvetica-like).
Logos are placeholder circles; the device loads real ESPN logos."""
from PIL import Image, ImageDraw, ImageFont
import sys, os
W, H = 480, 320
BLACK=(0,0,0); WHITE=(255,255,255); GRAY=(150,150,150); DIM=(110,110,110); LINE=(40,40,40)
RED=(226,58,48); GOLD=(201,162,39)
B="/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"
R="/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"
# em px ~ GFX yAdvance/1.15: 9pt=18, 12pt=24, 18pt=36, 24pt=48
F9, F12, F18, F24 = 18, 24, 36, 48
def font(px, bold=True): return ImageFont.truetype(B if bold else R, int(px))
def text(d, xy, s, px, fill=WHITE, anchor="mm", bold=True):
    d.text(xy, s, font=font(px, bold), fill=fill, anchor=anchor)
def fit(d, s, px, maxw):
    while px > 12 and d.textlength(s, font=font(px)) > maxw: px -= 1
    return px
def logo(d, cx, cy, r, color, label):
    d.ellipse([cx-r, cy-r, cx+r, cy+r], fill=color)
    text(d, (cx, cy), label, r*0.7, WHITE)
def new(): im=Image.new("RGB",(W,H),BLACK); return im, ImageDraw.Draw(im)

def rows(d, teams, scoreX, final=False):
    ys=(115,251)
    for i,(abbr,color,score) in enumerate(teams):
        cy=ys[i]
        logo(d, 64, cy, 40, color, abbr[0])
        dim = final and score < max(t[2] for t in teams)
        text(d, (124, cy), abbr, F18, GRAY if dim else WHITE, "lm")
        text(d, (scoreX, cy), str(score), F24*1.25, DIM if dim else WHITE, "rm")
    d.line([(24,183),(scoreX if not final else 456,183)], fill=LINE, width=1)

def live():
    im,d=new()
    d.ellipse([24,19,34,29], fill=RED); text(d,(44,24),"Q3  7:42",F12,WHITE,"lm")
    d.line([(0,46),(W,46)], fill=LINE)
    rows(d, [("ND",(20,60,120),24),("GT",(170,130,40),17)], 312)
    # possession marker (gold ellipse) after the abbreviation of the team with the ball
    dx=124+d.textlength("ND",font=font(F18))+32
    d.ellipse([dx-8, 115-5, dx+8, 115+5], fill=GOLD)
    d.line([(334,62),(334,304)], fill=LINE)
    cx=408
    text(d,(cx,92),"DOWN",F9,GRAY); text(d,(cx,124),"3rd & 4",fit(d,"3rd & 4",31,136))
    text(d,(cx,186),"BALL ON",F9,GRAY); text(d,(cx,218),"GT 18",fit(d,"GT 18",31,136))
    d.rounded_rectangle([cx-52,254,cx+52,280], radius=6, fill=RED); text(d,(cx,267),"RED ZONE",F9,WHITE)
    return im

def final():
    im,d=new()
    text(d,(24,24),"FINAL",F12,GRAY,"lm"); d.line([(0,46),(W,46)], fill=LINE)
    rows(d, [("ND",(20,60,120),52),("SYR",(220,110,30),17)], 440, final=True)
    return im

def upcoming():
    im,d=new()
    text(d,(24,24),"NEXT GAME",F12,GRAY,"lm"); d.line([(0,46),(W,46)], fill=LINE)
    logo(d,120,120,56,(20,60,120),"N"); logo(d,360,120,56,(110,60,140),"L")
    text(d,(120,208),"ND",F24); text(d,(360,208),"LSU",F24)
    text(d,(240,120),"@",F18,DIM)
    text(d,(240,262),"SAT, OCT 17",F12); text(d,(240,292),"3:30 PM",F12)
    return im

def top10():
    im,d=new()
    text(d,(24,24),"CFP RANKINGS",F12,GRAY,"lm"); text(d,(456,24),"WEEK 13",F12,GRAY,"rm"); d.line([(0,46),(W,46)], fill=LINE)
    # real CFP Week 13 top 10 from ESPN (2026-11-29)
    teams=[("Georgia",(186,12,47)),("Utah",(204,0,0)),("Texas",(191,87,0)),("Notre Dame",(20,60,120)),("Tennessee",(255,130,0)),
           ("Alabama",(158,27,50)),("Miami",(0,80,50)),("Wake Forest",(150,120,60)),("UCLA",(39,116,174)),("BYU",(0,46,93))]
    for i,(nm,col) in enumerate(teams):
        c,row=i//5,i%5
        x0=16+c*240; cy=76+row*48
        text(d,(x0+14,cy),str(i+1),F12,GOLD if nm=="Notre Dame" else GRAY,"mm")
        logo(d,x0+58,cy,18,col,nm[0])
        text(d,(x0+88,cy),nm,fit(d,nm,F12,124),WHITE,"lm")
    d.line([(240,62),(240,306)], fill=LINE)
    return im

def wrap(d, s, px, maxw, lines):
    f=font(px); words=s.split(); out=[]; cur=""
    for i,w in enumerate(words):
        t=(cur+" "+w).strip()
        if d.textlength(t,font=f)<=maxw: cur=t; continue
        out.append(cur); cur=w
        if len(out)==lines: break
    else:
        out.append(cur); cur=""
    if cur or len(out)>lines:      # cut: ellipsis on the last line
        l=out[lines-1]
        while d.textlength(l+"...",font=f)>maxw: l=l[:-1]
        out=out[:lines-1]+[l.rstrip()+"..."]
    return out[:lines]

def news():
    im,d=new()
    text(d,(24,24),"NOTRE DAME NEWS",F12,GRAY,"lm"); d.line([(0,46),(W,46)], fill=LINE)
    items=[("Betting lines for the CFP quarterfinals: Georgia, Notre Dame overwhelming favorites",
            "2h",True),
           ("Irish prepare for the Cotton Bowl with a full week of practices in South Bend",
            "1d",True),
           ("2026 College Football Playoff and bowl game schedule: When and where to watch",
            "4d",False)]
    y=58; LH=24; X=40; Wd=456-X
    for hl,sm,spec in items:
        h=wrap(d,hl,F9,Wd,2); s_=[sm]
        hh=len(h)*LH+(LH-2)
        if y+hh>312: break
        d.rectangle([24,y+3,27,y+hh-4], fill=GOLD if spec else LINE)
        for k,l in enumerate(h): text(d,(X,y+k*LH),l,F9,WHITE,"lt")
        text(d,(X,y+len(h)*LH-2),s_[0],F9,GRAY,"lt")
        y+=hh+14
    return im

def countdown():
    im,d=new()
    text(d,(24,24),"2027 SEASON",F12,GRAY,"lm"); d.line([(0,46),(W,46)], fill=LINE)
    text(d,(240,150),"272",F24*2.2,WHITE); text(d,(240,224),"DAYS TO KICKOFF",F12,GRAY)
    text(d,(240,272),"Sat, Aug 28",F12,GOLD)
    return im

out=sys.argv[1] if len(sys.argv)>1 else "."
for n,f in (("live",live),("upcoming",upcoming),("final",final),("top10",top10),("countdown",countdown),("news",news)):
    f().save(os.path.join(out,f"mockup_{n}.png"))
# contact sheet
names=["live","upcoming","final","top10","countdown","news"]
sheet=Image.new("RGB",(W*2+30,H*3+40),(30,30,30))
for i,n in enumerate(names):
    sheet.paste(Image.open(os.path.join(out,f"mockup_{n}.png")),(10+(i%2)*(W+10),10+(i//2)*(H+10)))
sheet.save(os.path.join(out,"mockup_sheet.png")); print("ok")
