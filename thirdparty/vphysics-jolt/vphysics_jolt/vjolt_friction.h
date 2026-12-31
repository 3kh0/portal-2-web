
#pragma once

#include "vjolt_object.h"

class JoltPhysicsFrictionSnapshot final : public IPhysicsFrictionSnapshot
{
public:
	JoltPhysicsFrictionSnapshot( JoltPhysicsObject *pObject );

	bool IsValid() override;

	IPhysicsObject *GetObject( int index ) override;
	int GetMaterial( int index ) override;

	void GetContactPoint( Vector &out ) override;

	void GetSurfaceNormal( Vector &out ) override;
	float GetNormalForce() override;
	float GetEnergyAbsorbed() override;

	void RecomputeFriction() override;
	void ClearFrictionForce() override;

	void MarkContactForDelete() override;
	void DeleteAllMarkedContacts( bool wakeObjects ) override;

	void NextFrictionData() override;
	float GetFrictionCoefficient() override;

private:
	JoltPhysicsObject *m_pObject;
	std::vector< JoltObjectContact > m_Contacts;
	size_t m_nCurrent = 0;
};
