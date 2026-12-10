#include <UniversalFhss.h>
#include <assert.h>
#include <string.h>

// Deterministic test provider checks framing, AAD and tamper rejection.
// Production uses AES-GCM on the target MCU.
class TestCrypto : public SharedFhss::Crypto {
    uint8_t mac(const uint8_t *key, const uint8_t *nonce, const uint8_t *aad,
                size_t aadLen, const uint8_t *data, size_t length) {
        uint8_t x=0;
        for (size_t i=0;i<16;i++) x^=key[i];
        for (size_t i=0;i<12;i++) x^=nonce[i];
        for (size_t i=0;i<aadLen;i++) x^=aad[i];
        for (size_t i=0;i<length;i++) x^=data[i];
        return x;
    }
  public:
    bool seal(const uint8_t *k,const uint8_t *n,const uint8_t *a,size_t al,
              const uint8_t *p,size_t l,uint8_t *c,uint8_t *t) override {
        for (size_t i=0;i<l;i++) c[i]=p[i]^k[i%16];
        memset(t,mac(k,n,a,al,c,l),16); return true;
    }
    bool open(const uint8_t *k,const uint8_t *n,const uint8_t *a,size_t al,
              const uint8_t *c,size_t l,const uint8_t *t,uint8_t *p) override {
        for (size_t i=0;i<16;i++) if(t[i]!=mac(k,n,a,al,c,l)) return false;
        for (size_t i=0;i<l;i++) p[i]=c[i]^k[i%16];
        return true;
    }
};

int main() {
    SharedFhss::Schedule s(0x1234);
    const uint8_t expected[]={21,12,34,13,48,46,10,6,45,4};
    for (uint32_t i=0;i<10;i++) assert(s.channel(i)==expected[i]);
    bool seen[50]={};
    for (uint32_t i=0;i<50;i++) { assert(!seen[s.channel(i)]); seen[s.channel(i)]=true; assert(s.channel(i)==s.channel(i+50)); }
    assert(s.frequencyHz(0)>=902250000 && s.frequencyHz(0)<=926750000);
    SharedFhss::TxBudget b;
    assert(b.reserve(4,10000,30000)); assert(b.reserve(4,41000,30000));
    assert(!b.reserve(4,72000,10000)); assert(!b.reserve(4,65000,11000));
    assert(b.reserve(5,10000,70000)); assert(!b.reserve(5,10000,1));
    TestCrypto crypto; uint8_t key[16]={1}; uint8_t packet[SharedFhss::kMaxPacket];
    uint8_t message[SharedFhss::kMaxData]; for(size_t i=0;i<sizeof(message);i++) message[i]=i;
    SharedFhss::Header h{1,3,0x1234,8,9,10};
    size_t n=SharedFhss::encode(h,message,sizeof(message),key,crypto,packet);
    assert(n==SharedFhss::kMaxPacket);
    SharedFhss::Header got{}; uint8_t plain[SharedFhss::kMaxData]; uint8_t length=0;
    assert(SharedFhss::decode(packet,n,0x1234,key,crypto,got,plain,length));
    assert(length==sizeof(message) && memcmp(message,plain,length)==0 && got.slot==10);
    SharedFhss::ReplayGuard replay; assert(replay.accept(got)); assert(!replay.accept(got));
    packet[16]^=1; assert(!SharedFhss::decode(packet,n,0x1234,key,crypto,got,plain,length));
}
