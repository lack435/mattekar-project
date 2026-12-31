// Snap across unused gaps between bands. Interpolated stem U can fall
// just below 10, which would otherwise keep bare stalks outside spring.
float id=floor(Flow.x*.5+.25);
float u=saturate(Flow.x-2.*id);
float v=abs(Flow.y);
float blade=pow(max(.00001,4.*u*(1.-u)),.55);
float profile=id<1.5 ? .84*blade : id<2.5 ? blade*(.58+.43*u) : id<3.5 ? .83*pow(blade,.73) : .67*blade*(1.26-.48*u);
// The bloom, including its short stem, is a separate set of faces in UV band 5.
float Cut=id>=5. ? step(.5,Spring) : id<.5 ? 1. : step(v,profile);
