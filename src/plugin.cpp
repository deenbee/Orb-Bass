#include "plugin.hpp"

Plugin* pluginInstance;

void init(Plugin* p) {
	pluginInstance = p;
	p->addModel(modelOrbBass);
	p->addModel(modelOrbFx);
	p->addModel(modelOrbPcf);
	p->addModel(modelOrbVinyl);
	p->addModel(modelOrbBcsh);
	p->addModel(modelOrbWalk);
	p->addModel(modelOrbMix);
}
