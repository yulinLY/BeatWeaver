#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "RhythmDensity.h"
#include "ZipExporter.h"
#include <cstdio>
#include <cmath>
#include <vector>
int main(){
    SetConsoleOutputCP(CP_UTF8);
    bw::AudioData audio; std::string err;
    bw::loadAudio("misc/input.mp3", audio, err, [](std::size_t,std::size_t){});
    // 直接算全曲的频带占比，看人声判据的阈值是否合理
    const int frameSize=2048, hopSize=512;
    const double frameRate=(double)audio.sampleRate/hopSize;
    const size_t frames=(audio.samples.size()-frameSize)/hopSize+1;
    std::vector<double> window(frameSize);
    for(int i=0;i<frameSize;++i) window[i]=0.5-0.5*std::cos(2.0*3.14159265*i/(frameSize-1));
    std::vector<double> re(frameSize), im(frameSize);
    double sumBass=0,sumMid=0,sumTreble=0,sumTotal=0;
    int n=0;
    for(size_t f=0;f<frames;f+=8){
        size_t off=f*hopSize;
        for(int i=0;i<frameSize;++i){ re[i]=audio.samples[off+i]*window[i]; im[i]=0; }
        bw::detail::fft(re,im);
        double binHz=(double)audio.sampleRate/frameSize;
        for(int k=1;k<=frameSize/2;++k){
            double m=std::sqrt(re[k]*re[k]+im[k]*im[k]);
            double hz=k*binHz;
            sumTotal+=m;
            if(hz<150) sumBass+=m;
            else if(hz>=300 && hz<=3400) sumMid+=m;
            else if(hz>6000) sumTreble+=m;
        }
        ++n;
    }
    std::printf("全曲频带占比（n=%d 帧）:\n", n);
    std::printf("  低频 <150Hz    : %.1f%%\n", 100*sumBass/sumTotal);
    std::printf("  中频 300-3400  : %.1f%%\n", 100*sumMid/sumTotal);
    std::printf("  高频 >6000Hz   : %.1f%%\n", 100*sumTreble/sumTotal);
    std::printf("\n当前人声判据: 中频>=45%% 且 低频<=35%% 且 高频<=25%%\n");
    return 0;
}
