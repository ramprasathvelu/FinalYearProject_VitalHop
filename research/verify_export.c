/* Compile on the desktop with the same C feature extractor and float weights. */
#include <stdint.h>
#include <stdio.h>
#include "../firmware/monitor/main/predict.h"
#include "../firmware/monitor/main/af_replay.h"
int rhythm_features(const int16_t *,float *);
int main(void){
    const int16_t *fixtures[]={replay_0,replay_1};
    for(int label=0;label<2;label++){
        float f[6];
        if(!rhythm_features(fixtures[label],f))return 1;
        printf("%d,%.9f\n",label,(double)af_predict(f));
    }
    return 0;
}
