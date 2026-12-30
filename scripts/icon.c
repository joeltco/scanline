#include <stdlib.h>
#include <png.h>
#define W 320
typedef unsigned char u8;
/* Hand-cut SCANLINE letterforms. Coordinates before shear, 38 rows high. */
static int letter(char ch, int x, int y)
{
	int edge = y < 19 ? y : 37-y;
	int cut = edge < 6 ? 6-edge : 0;
	switch (ch) {
	case 'S':
		if (y < 8) return x >= cut && x < 30-cut;
		if (y < 15) return x < 10 || (y < 11 && x >= 20);
		if (y < 23) return x >= y-17 && x < 30-(20-y);
		if (y < 30) return x >= 20 || (y >= 27 && x < 10);
		return x >= cut && x < 30-cut;
	case 'C':
		return x >= cut && x < 30-cut && (edge < 8 || x < 10 || (edge < 14 && x >= 20));
	case 'A':
		if (y < 8) return x >= cut && x < 30-cut;
		return x < 10 || x >= 20 || (y >= 19 && y < 27);
	case 'N':
		return x < 9 || x >= 21 || (x >= (y*18)/38 && x < 12+(y*18)/38);
	case 'L': return x < 10 || y >= 30;
	case 'I': return 1;
	case 'E': return x < 10 || edge < 8 || (y >= 15 && y < 23 && x < 24);
	default: return 0;
	}
}

static const u8 (*wordmark_mask(void))[W]
{
	static u8 mask[40][W];
	static int ready;
	static const int widths[] = {30,30,30,30,26,11,30,28};
	if (!ready) {
		int left = 31;
		for (int i = 0; i < 8; i++) {
			for (int y = 0; y < 38; y++)
				for (int x = 0; x < widths[i]; x++)
					mask[y+1][left+x+(37-y)/5] = letter("SCANLINE"[i], x, y);
			left += widths[i]+5;
		}
		ready = 1;
	}
	return mask;
}
static u8 pixels[48][128][4];
void put(int x,int y,unsigned c){
 if(x<0||x>=128||y<0||y>=48)return;
 u8 *p=pixels[y][x];p[0]=c>>16;p[1]=c>>8;p[2]=c;p[3]=255;
}
int main(){
 const u8 (*m)[W]=wordmark_mask();
 for(int y=0;y<48;y++)for(int x=0;x<128;x++){
 int a=x-64,b=y-38;
 if((x<4?4-x:x>123?x-123:0)+(y<4?4-y:y>43?y-43:0)>4) continue;
 unsigned c=0x130f21+y*0x020001;
 if(a*a+b*b<240&&y%3)c=0xffac49;
 if(y>=38)c=(y==38||y==41||y==46||a*10%(y-23)==0)?0xac4229:0x211222;
 if(y==4&&x>10&&x<118)c=0xd77837;
 if(abs(a)+abs(y-4)<3)c=0xffe793;
 put(x,y,c);
 }
 for(int d=3;d>=0;d--)for(int y=0;y<17;y++)for(int x=0;x<116;x++)
 if(m[1+y*37/16][31+x*255/115])
 put(x+6,y+10+d,d==3?0x130911:d?0xa33d14:y<2?0xfff4cc:y<9?0xffce74-y*0x000705:y==9?0xd06721:0xffed96-(y-10)*0x000d0e);
 png_image i={.version=PNG_IMAGE_VERSION,.width=128,.height=48,.format=PNG_FORMAT_RGBA};
 return !png_image_write_to_file(&i,"icon.png",0,pixels,0,NULL);
}
