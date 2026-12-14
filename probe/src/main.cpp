#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
// Probe: LCD on HSPI 14/13/12, CS15 DC2 BL21. Touch: try shared bus (CS33) and CYD bus (25/32/39, CS33).
SPIClass hs(HSPI);
uint32_t lcdRead(uint8_t cmd, int n, bool dummy){
  hs.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
  digitalWrite(15,LOW); digitalWrite(2,LOW); hs.transfer(cmd); digitalWrite(2,HIGH);
  uint32_t v=0; if(dummy) hs.transfer(0);
  for(int i=0;i<n;i++) v=(v<<8)|hs.transfer(0);
  digitalWrite(15,HIGH); hs.endTransaction(); return v;
}
uint16_t xpt(SPIClass&s,uint8_t cmd){
  s.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(33,LOW); s.transfer(cmd); uint16_t v=s.transfer16(0)>>3; digitalWrite(33,HIGH);
  s.endTransaction(); return v;
}
void setup(){
  pinMode(5,OUTPUT); digitalWrite(5,HIGH);   // SD CS idle FIRST
  pinMode(21,OUTPUT); digitalWrite(21,LOW);   // backlight off
  Serial.begin(115200); delay(500); Serial.println("\n== probe v2");
  pinMode(15,OUTPUT);digitalWrite(15,HIGH);pinMode(2,OUTPUT);pinMode(33,OUTPUT);digitalWrite(33,HIGH);
   pinMode(36,INPUT);
  hs.begin(14,12,13,-1);
  digitalWrite(15,LOW);digitalWrite(2,LOW);hs.transfer(0x01);digitalWrite(15,HIGH);delay(150);
  Serial.printf("RDDID04 dummy: %06lX\n", lcdRead(0x04,3,true));
  Serial.printf("RDDID04 nodum: %06lX\n", lcdRead(0x04,3,false));
  Serial.printf("ILI D3: %06lX\n", lcdRead(0xD3,3,true));
  SPIClass vs(VSPI); vs.begin(18,19,23,5);
  if(SD.begin(5,vs,10000000)) Serial.printf("SD ok type=%d size=%lluMB\n",SD.cardType(),SD.cardSize()>>20);
  else Serial.println("SD fail");
  Serial.println("backlight ramp"); ledcAttach(21,5000,8);
  for(int d=0;d<=255;d+=5){ledcWrite(21,d);delay(20);} Serial.println("backlight full");
  Serial.printf("DA/DB/DC: %02lX %02lX %02lX\n", lcdRead(0xDA,1,false), lcdRead(0xDB,1,false), lcdRead(0xDC,1,false));
}
void loop(){
  uint16_t a=xpt(hs,0x90), b=xpt(hs,0xD0), z=xpt(hs,0xB0);
  Serial.printf("shared: x%4u y%4u z%4u irq36=%d\n",a,b,z,digitalRead(36));
  delay(500);
}
