// Touch wiring diagnostic: reads XPT2046 via (A) TFT_eSPI shared bus and (B) bit-banged separate bus 25/32/39.
#include <Arduino.h>
#include <TFT_eSPI.h>
TFT_eSPI tft;
constexpr int B_CLK=25, B_MOSI=32, B_MISO=39, T_CS=33, T_IRQ=36;
uint16_t bb(uint8_t cmd){
  digitalWrite(T_CS,LOW);
  for(int i=7;i>=0;i--){digitalWrite(B_MOSI,(cmd>>i)&1);delayMicroseconds(2);digitalWrite(B_CLK,HIGH);delayMicroseconds(2);digitalWrite(B_CLK,LOW);}
  uint16_t v=0;
  for(int i=0;i<16;i++){digitalWrite(B_CLK,HIGH);delayMicroseconds(2);v=(v<<1)|digitalRead(B_MISO);digitalWrite(B_CLK,LOW);delayMicroseconds(2);}
  digitalWrite(T_CS,HIGH); return v>>3;
}
void setup(){
  Serial.begin(115200);
  tft.init(); tft.setRotation(0); tft.fillScreen(TFT_NAVY);
  pinMode(21,OUTPUT); digitalWrite(21,HIGH);
  tft.setTextColor(TFT_WHITE,TFT_NAVY); tft.setTextDatum(MC_DATUM);
  tft.drawString("touch test",120,130,4); tft.drawString("press & hold anywhere",120,170,2);
  pinMode(T_IRQ,INPUT);
}
void loop(){
  uint16_t ax,ay; tft.getTouchRaw(&ax,&ay); uint16_t az=tft.getTouchRawZ();
  pinMode(B_CLK,OUTPUT); pinMode(B_MOSI,OUTPUT); pinMode(B_MISO,INPUT); digitalWrite(B_CLK,LOW);
  uint16_t bx=bb(0xD0), by=bb(0x90), bz1=bb(0xB0), bz2=bb(0xC0);
  digitalWrite(T_CS,HIGH);
  Serial.printf("irq=%d | A shared: x%4u y%4u z%4u | B sep: x%4u y%4u z1%4u z2%4u\n",digitalRead(T_IRQ),ax,ay,az,bx,by,bz1,bz2);
  delay(250);
}
