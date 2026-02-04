#ifndef decal_clusters_srt_h
#define decal_clusters_srt_h

BEGIN_SRT(DecalClustersSrtData)
#include "PersistentSet.h"
#include "PerFrameSet.h"
	BEGIN_SRT_SET(PerDraw)
		DECL_RWBUFFER(PerDraw, RWBuffer(uint), gDecalClustersCountRW)
		DECL_RWBUFFER(PerDraw, RWBuffer(uint), gDecalClustersRW)
	END_SRT_SET(PerDraw)
END_SRT(DecalClustersSrtData)

#endif /* decal_clusters_srt_h */