#include "openosc/acquisition/grid.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#if defined(__arm__) || defined(__thumb__)
#include "arm_math.h"
#endif

namespace openosc::scope {
namespace {
constexpr double Pi = 3.14159265358979323846;
constexpr unsigned Nfft = SpectrumStorage::Capacity;
constexpr double Nan = std::numeric_limits<double>::quiet_NaN();
static_assert(Nfft == 2048);
static_assert(3 * GridResult::SpectrumBins <= Nfft / 2 + 1);

struct Oscillator {
    double re = 1, im = 0, c, s;
    explicit Oscillator(double step) : c(std::cos(step)), s(std::sin(step)) {}
    void advance() { const double r = re*c-im*s; im = re*s+im*c; re = r; }
};

// Four cascaded length-R boxcars, evaluated as a finite FIR. Unlike floating
// CIC integrators this cannot lose mHz-scale signals to fourth-order comb
// cancellation after thousands of outputs. The existing FFT output buffer
// holds the kernel, and the signal loops use oscillator recurrences.
unsigned kernel(float *out, unsigned r) {
    const unsigned length = 4*(r-1)+1;
    const double gain = double(r)*r*r*r;
    constexpr int coefficient[5] = {1,-4,6,-4,1};
    for (unsigned n=0; n<length; ++n) {
        int64_t value=0;
        for (unsigned k=0; k<=4 && k*r<=n; ++k) {
            const int64_t t=n-k*r;
            value += coefficient[k]*(t+1)*(t+2)*(t+3)/6;
        }
        out[n]=float(value/gain);
    }
    return length;
}
double response(double frequency, double sampleRate, unsigned step) {
    if (frequency == 0 || step == 1) return 1;
    const double a=Pi*frequency/sampleRate;
    const double v=std::sin(a*step)/(step*std::sin(a));
    return v*v*v*v;
}

bool fft(SpectrumStorage &s) {
#if defined(__arm__) || defined(__thumb__)
    arm_rfft_fast_instance_f32 instance;
    if (arm_rfft_fast_init_f32(&instance, Nfft)!=ARM_MATH_SUCCESS) return false;
    arm_rfft_fast_f32(&instance,s.real,s.imaginary,0);
#else
    // Native tests use the same packed real-output convention as CMSIS. The
    // radix-2 fallback needs no heap and only the two supplied FFT arrays.
    std::fill(s.imaginary,s.imaginary+Nfft,0.f);
    for (unsigned i=1,j=0; i<Nfft; ++i) {
        unsigned bit=Nfft>>1;
        for (; j&bit; bit>>=1) j^=bit;
        j^=bit;
        if (i<j) std::swap(s.real[i],s.real[j]);
    }
    for (unsigned length=2; length<=Nfft; length<<=1) {
        const double a=-2*Pi/length, c=std::cos(a), d=std::sin(a);
        for (unsigned base=0; base<Nfft; base+=length) {
            double wr=1,wi=0;
            for (unsigned k=0; k<length/2; ++k) {
                const unsigned p=base+k,q=p+length/2;
                const double r=wr*s.real[q]-wi*s.imaginary[q];
                const double im=wr*s.imaginary[q]+wi*s.real[q];
                const double pr=s.real[p],pi=s.imaginary[p];
                s.real[p]=float(pr+r); s.imaginary[p]=float(pi+im);
                s.real[q]=float(pr-r); s.imaginary[q]=float(pi-im);
                const double next=wr*c-wi*d; wi=wr*d+wi*c; wr=next;
            }
        }
    }
    const float dc=s.real[0],nyquist=s.real[Nfft/2];
    for (unsigned k=Nfft/2-1; k>0; --k) {
        s.imaginary[2*k+1]=s.imaginary[k];
        s.imaginary[2*k]=s.real[k];
    }
    s.imaginary[0]=dc; s.imaginary[1]=nyquist;
#endif
    return true;
}

bool spectrum(SpectrumStorage &s, unsigned count, double outputRate,
              double inputRate, unsigned step, GridMetric metric, GridResult &r) {
    double mean=0,ws=0,w2=0;
    for (unsigned i=0;i<count;++i) mean+=s.real[i];
    mean/=count;
    Oscillator hann(2*Pi/(count-1));
    for (unsigned i=0;i<count;++i) {
        const double w=.5-.5*hann.re;
        s.real[i]=float((s.real[i]-mean)*w); ws+=w; w2+=w*w;
        hann.advance();
    }
    std::fill(s.real+count,s.real+Nfft,0.f);
    if (!fft(s)) return false;
    const double df=outputRate/Nfft;
    // Zero-padding changes bin spacing, never the observing window or ENBW.
    const double enbwBins=Nfft*w2/(ws*ws);
    r.binHz=df; r.resolutionHz=outputRate*w2/(ws*ws);
    const unsigned m=unsigned(metric);
    const unsigned last=std::min<unsigned>(Nfft/2-1,unsigned(std::ceil(10/df))+1);
    double power=0;
    unsigned peak=0;
    for (unsigned k=0;k<=last;++k) {
        const double f=k*df;
        double mag=k ? std::hypot(s.imaginary[2*k],s.imaginary[2*k+1])*2/ws : 0;
        double correction=response(f,inputRate,step);
        if (metric==GridMetric::Frequency && k) {
            const double a=Pi*f/outputRate;
            correction*=std::sin(a)/a; // first difference of phasor angle
        }
        mag/=std::max(correction,1e-6);
        s.real[k]=float(mag);
        if (f>=.05 && f<=10 && (!peak || mag>s.real[peak])) peak=k;
        const double overlap=std::max(0.,std::min(4.,f+df/2)-std::max(3.,f-df/2));
        power+=mag*mag*(overlap/df)/(2*enbwBins);
    }
    r.bandRms[m]=float(std::sqrt(power));
    double offset=0,peakValue=peak ? s.real[peak] : 0;
    if (peak>1 && peak<last && s.real[peak]>0) {
        const double a=std::log(std::max(double(s.real[peak-1]),1e-20));
        const double b=std::log(double(s.real[peak]));
        const double c=std::log(std::max(double(s.real[peak+1]),1e-20));
        const double denominator=a-2*b+c;
        if (std::abs(denominator)>1e-12) {
            offset=std::clamp(.5*(a-c)/denominator,-.5,.5);
            peakValue=std::exp(b-.25*(a-c)*offset);
        }
    }
    r.peakHz[m]=float((peak+offset)*df);
    r.peakAmplitude[m]=float(peakValue);
    for (unsigned i=0;i<GridResult::SpectrumBins;++i) {
        const double bin=(10.*i/(GridResult::SpectrumBins-1))/df;
        const unsigned k=std::min<unsigned>(unsigned(bin),last-1);
        s.amplitude[m*GridResult::SpectrumBins+i]=float(s.real[k]+(s.real[k+1]-s.real[k])*(bin-k));
    }
    // Median amplitude per FFT bin, excluding the dominant tone's main lobe.
    unsigned noiseCount=0;
    for (unsigned k=1;k<=last && k*df<=10;++k)
        if (k*df>=.5 && (k+3<peak || k>peak+3)) s.real[noiseCount++]=s.real[k];
    if (noiseCount) {
        std::nth_element(s.real,s.real+noiseCount/2,s.real+noiseCount);
        r.noiseFloor[m]=s.real[noiseCount/2];
    }
    return true;
}
}

bool GridAnalyzer::calculate(SpectrumStorage &s, const FrameView &frame,
                             Channel channel, GridResult &r) {
    r={}; s.result={}; s.windowCount=0; s.weightSum=0;
    std::fill(s.amplitude,s.amplitude+3*GridResult::SpectrumBins,0.f);
    const auto &meta=frame.metadata();
    const unsigned ch=unsigned(channel);
    r.sequence=meta.sequence; r.timestampUs=meta.timestampUs;
    if (!frame.valid() || ch>1 || !meta.channels[ch].enabled) {
        r.flags|=GridResult::InvalidInput; return false;
    }
    const auto &cm=meta.channels[ch];
    const double fs=meta.samplesPerSecond.value();
    r.sampleRateHz=fs; r.durationSeconds=meta.samples/fs;
    if (!meta.timingVerified) r.flags|=GridResult::TimingUnverified;
    if (!cm.calibrated) r.flags|=GridResult::Uncalibrated;
    if (cm.coupling==Coupling::Ac) r.flags|=GridResult::AcCoupled;
    r.voltsPerCode=cm.calibrated ? cm.voltsPerCode*cm.probeNumerator/cm.probeDenominator : Nan;
    r.rmsVolts=Nan;
    if (r.durationSeconds<10 || meta.samples<1024) {
        r.flags|=GridResult::ShortWindow; return false;
    }
    if (fs<500 || r.durationSeconds>65) {
        r.flags|=GridResult::BandwidthLimited; return false;
    }
    const unsigned step=std::max<unsigned>(unsigned(std::ceil(fs/100)),(meta.samples+Nfft+5)/(Nfft+3));
    const unsigned length=4*(step-1)+1;
    if (length>Nfft || meta.samples<length+10*step) {
        r.flags|=GridResult::BandwidthLimited; return false;
    }
    const unsigned count=std::min<unsigned>(Nfft,(meta.samples-length)/step+1);
    const double rate=fs/step;
    if (rate<30) { r.flags|=GridResult::BandwidthLimited; return false; }

    double sum=0,square=0;
    int lo=127,hi=-128;
    unsigned clipped=0;
    auto stats=frame.cursor(channel);
    stats.run(meta.samples,[&](int16_t x) {
        sum+=x; square+=double(x)*x; lo=std::min(lo,int(x)); hi=std::max(hi,int(x));
        if (x<=-127 || x>=126) ++clipped;
    });
    const double mean=sum/meta.samples;
    r.clippedFraction=float(clipped)/meta.samples;
    if (clipped) r.flags|=GridResult::Clipped;
    r.rmsVolts=std::sqrt(std::max(0.,square/meta.samples-mean*mean))*r.voltsPerCode;
    if (hi-lo<16) { r.flags|=GridResult::LowSignal; return false; }

    // Hysteretic positive crossings and linear regression over their cycle
    // numbers reject edge noise and avoid using one quantized period as f0.
    const double hysteresis=std::max(2.,(hi-lo)*.025);
    bool armed=false,haveCrossing=false;
    double previous=0,lastCrossing=0,cycle=0,sx=0,sy=0,sxx=0,sxy=0;
    unsigned crossings=0,index=0;
    auto edges=frame.cursor(channel);
    edges.run(meta.samples,[&](int16_t code) {
        const double x=code-mean;
        if (x < -hysteresis) armed=true;
        if (armed && previous<=0 && x>0 && index) {
            const double at=index-1-previous/(x-previous);
            if (!haveCrossing) { lastCrossing=at; haveCrossing=true; }
            else {
                const double periods=(at-lastCrossing)*50/fs;
                const unsigned skipped=std::max(1U,unsigned(std::lround(periods)));
                const double f=skipped*fs/(at-lastCrossing);
                if (f>=44 && f<=56) {
                    cycle+=skipped; lastCrossing=at;
                    sx+=cycle; sy+=at; sxx+=cycle*cycle; sxy+=cycle*at; ++crossings;
                }
            }
            armed=false;
        }
        previous=x; ++index;
    });
    const double denominator=crossings*sxx-sx*sx;
    const double period=denominator>0 ? (crossings*sxy-sx*sy)/denominator : 0;
    const double f0=period>0 ? fs/period : 0;
    if (crossings<100 || f0<45 || f0>55) { r.flags|=GridResult::CarrierMissing; return false; }
    r.fundamentalHz=f0;
    const double omega=2*Pi*f0/fs;

    // Fit only the constant-frequency fundamental and a DC offset. Its slow
    // modulation is retained in the sidebands and the separate phasor traces.
    double xc=0,xs=0,cc=0,ss=0,cs=0,sc=0,sn=0;
    Oscillator carrier(omega);
    auto fit=frame.cursor(channel);
    fit.run(meta.samples,[&](int16_t x) {
        xc+=x*carrier.re; xs+=x*carrier.im; cc+=carrier.re*carrier.re;
        ss+=carrier.im*carrier.im; cs+=carrier.re*carrier.im;
        sc+=carrier.re; sn+=carrier.im; carrier.advance();
    });
    cc-=sc*sc/meta.samples; ss-=sn*sn/meta.samples; cs-=sc*sn/meta.samples;
    xc-=mean*sc; xs-=mean*sn;
    const double determinant=cc*ss-cs*cs;
    if (!(determinant>1)) { r.flags|=GridResult::CarrierMissing; return false; }
    const double a=(xc*ss-xs*cs)/determinant, b=(xs*cc-xc*cs)/determinant;
    const double dc=mean-(a*sc+b*sn)/meta.samples;
    // Crossings alone can count a 10 Hz wave as five skipped 50 Hz cycles.
    // Require coherent energy at the fitted carrier, not merely a plausible
    // crossing interval or leaked magnitude after mixing an unrelated tone.
    if (std::hypot(a,b)<8) { r.flags|=GridResult::CarrierMissing; return false; }

    kernel(s.imaginary,step);
    Oscillator start(omega*step);
    const Oscillator increment(omega);
    double previousI=0,previousQ=0,magnitudeMean=0,frequencyMean=0;
    for (unsigned j=0;j<count;++j) {
        Oscillator phase=increment; phase.re=start.re; phase.im=start.im;
        auto reader=frame.cursor(channel,j*step);
        double inPhase=0,quadrature=0;
        unsigned n=0;
        reader.run(length,[&](int16_t code) {
            const double x=(code-dc)*s.imaginary[n++];
            inPhase+=x*phase.re; quadrature-=x*phase.im; phase.advance();
        });
        inPhase*=2; quadrature*=2;
        const double magnitude=std::hypot(inPhase,quadrature);
        s.real[j]=float(magnitude); magnitudeMean+=magnitude;
        if (j) {
            const double delta=std::atan2(previousI*quadrature-previousQ*inPhase,
                                          previousI*inPhase+previousQ*quadrature);
            s.weights[j]=float(delta*rate/(2*Pi)*1000);
            frequencyMean+=s.weights[j];
        }
        previousI=inPhase; previousQ=quadrature; start.advance();
    }
    magnitudeMean/=count;
    if (!(magnitudeMean>=8)) { r.flags|=GridResult::LowSignal; return false; }
    s.weights[0]=s.weights[1];
    r.fundamentalHz+=frequencyMean/(count-1)/1000;
    for (unsigned j=0;j<count;++j) s.real[j]=float((s.real[j]/magnitudeMean-1)*100);
    r.durationSeconds=count/rate;
    if (!spectrum(s,count,rate,fs,step,GridMetric::Amplitude,r)) return false;
    std::copy(s.weights,s.weights+count,s.real);
    if (!spectrum(s,count,rate,fs,step,GridMetric::Frequency,r)) return false;

    if (!cm.calibrated || cm.coupling==Coupling::Ac) {
        r.bandRms[2]=r.peakHz[2]=r.peakAmplitude[2]=r.noiseFloor[2]=float(Nan);
        std::fill(s.amplitude+2*GridResult::SpectrumBins,s.amplitude+3*GridResult::SpectrumBins,float(Nan));
    } else {
        kernel(s.imaginary,step);
        Oscillator residualStart(omega*step);
        for (unsigned j=0;j<count;++j) {
            Oscillator phase=increment; phase.re=residualStart.re; phase.im=residualStart.im;
            auto reader=frame.cursor(channel,j*step);
            double value=0; unsigned n=0;
            reader.run(length,[&](int16_t code) {
                value+=(code-dc-a*phase.re-b*phase.im)*s.imaginary[n++]; phase.advance();
            });
            s.real[j]=float(value*r.voltsPerCode); residualStart.advance();
        }
        if (!spectrum(s,count,rate,fs,step,GridMetric::Residual,r)) return false;
    }
    r.valid=true;
    return true;
}
} // namespace openosc::scope
