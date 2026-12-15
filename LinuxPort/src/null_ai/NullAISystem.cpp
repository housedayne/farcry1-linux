////////////////////////////////////////////////////////////////////////////
//  Far Cry Linux port: stand-in AI module (cryaisystem.so).
//
//  13 of CryAISystem's 21 source files, including its core, are missing from
//  the source release, so the real module cannot be built. The engine and
//  game code call the AI system in about 40 places and mostly assume it
//  exists, so running without any AI module crashes as soon as a level loads.
//
//  This module implements IAISystem with no-ops: no AI objects are created
//  (CreateAIObject returns NULL, which the callers handle), searches find
//  nothing, updates do nothing, and auto-balance keeps only its multipliers. It is enough for multiplayer levels,
//  which have no AI-controlled characters. Single-player needs the real AI.
////////////////////////////////////////////////////////////////////////////
#include <platform.h>
#include <ISystem.h>
#include <ILog.h>
#include <IAgent.h>
#include <IAISystem.h>

namespace
{
// The game calls GetAutoBalanceInterface() without a null check when a level
// loads, so the null AI provides a do-nothing one.
class CNullAutoBalance : public IAutoBalance
{
public:
	void RegisterPlayerDeath() {}
	void RegisterPlayerFire(int) {}
	void RegisterPlayerHit() {}
	void RegisterEnemyLifetime(float) {}
	void RegisterVehicleDestroyed() {}
	void SetAllowedDeathCount(int) {}
	void Checkpoint() {}
	void GetAutobalanceStats(AIBalanceStats& stats) { stats = AIBalanceStats(); }
	void SetMultipliers(float a, float g, float h) { m_fAccuracy = a; m_fAggression = g; m_fHealth = h; }
	void GetMultipliers(float& a, float& g, float& h) { a = m_fAccuracy; g = m_fAggression; h = m_fHealth; }
private:
	float m_fAccuracy = 1.0f, m_fAggression = 1.0f, m_fHealth = 1.0f;
};

class CNullAISystem : public IAISystem
{
public:
	explicit CNullAISystem(ISystem* pSystem) : m_pSystem(pSystem) {}

	bool Init(ISystem* pSystem, const char*, const char*) { m_pSystem = pSystem; return true; }
	void ShutDown() {}
	void Update() {}
	void FlushSystem() {}
	const ObstacleData GetObstacle(int) { return ObstacleData(); }

	IAIObject* CreateAIObject(unsigned short, void*) { return NULL; }
	IGoalPipe* CreateGoalPipe(const char*) { return NULL; }
	IGoalPipe* OpenGoalPipe(const char*) { return NULL; }
	IAIObject* GetAIObjectByName(unsigned short, const char*) { return NULL; }
	IAIObject* GetNearestObjectOfType(const Vec3&, unsigned int, float, IAIObject*) { return NULL; }
	IAIObject* GetNearestObjectOfType(IAIObject*, unsigned int, float, int) { return NULL; }
	IAIObject* GetNearestToObject(IAIObject*, unsigned short, float) { return NULL; }

	void Release() { delete this; }
	void Reset() {}
	void RemoveObject(IAIObject*) {}
	void SoundEvent(int, const Vec3&, float, float, float, IAIObject*) {}

	bool CreatePath(const char*, EnumAreaType, float) { return true; }
	void AddPointToPath(const Vec3&, const char*, EnumAreaType) {}
	void DeletePath(const char*) {}

	void SendSignal(unsigned char, int, const char*, IAIObject*) {}
	void SendAnonimousSignal(int, const char*, const Vec3&, float, IAIObject*) {}
	void LoadTriangulation(const char*, const char*) {}
	int GetGroupCount(int) { return 0; }
	void SetAssesmentMultiplier(unsigned short, float) {}
	void SetSpeciesThreatMultiplier(int, float) {}

	IGraph* GetNodeGraph() { return NULL; }
	IGraph* GetHideGraph() { return NULL; }
	bool CheckInside(const Vec3&, int& nBuildingID, IVisArea*& pArea, bool)
	{
		nBuildingID = -1;
		pArea = NULL;
		return false;
	}
	IAutoBalance* GetAutoBalanceInterface() { return &m_autoBalance; }
	void DumpStateOf(IAIObject*) {}
	void DebugDraw(IRenderer*) {}
	float GetPerceptionValue(IAIObject*) { return 0.0f; }
	int GetAITickCount() { return 0; }
	void GetMemoryStatistics(ICrySizer*) {}
	void SetTheSkip(IPhysicalEntity*) {}
	bool IntersectsForbidden(const Vec3&, const Vec3& vEnd, Vec3& vClosestPoint)
	{
		vClosestPoint = vEnd;
		return false;
	}

private:
	ISystem* m_pSystem;
	CNullAutoBalance m_autoBalance;
};
}

extern "C" __attribute__((visibility("default"))) IAISystem* CreateAISystem(ISystem* pSystem)
{
	if (pSystem && pSystem->GetILog())
		pSystem->GetILog()->Log("Using the null AI system: the AI source is not part of this release, so there are no AI characters");
	return new CNullAISystem(pSystem);
}
