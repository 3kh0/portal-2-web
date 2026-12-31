
#include "cbase.h"

#include "vjolt_friction.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

// contacts are looked up when asked for, jolt keeps no list per body

JoltPhysicsFrictionSnapshot::JoltPhysicsFrictionSnapshot( JoltPhysicsObject *pObject )
	: m_pObject( pObject )
{
	pObject->GatherContacts( m_Contacts );
}

bool JoltPhysicsFrictionSnapshot::IsValid()
{
	return m_nCurrent < m_Contacts.size();
}

//-------------------------------------------------------------------------------------------------

IPhysicsObject *JoltPhysicsFrictionSnapshot::GetObject( int index )
{
	return index == 0 ? m_pObject : m_Contacts[ m_nCurrent ].pOther;
}

int JoltPhysicsFrictionSnapshot::GetMaterial( int index )
{
	return GetObject( index )->GetMaterialIndex();
}

//-------------------------------------------------------------------------------------------------

void JoltPhysicsFrictionSnapshot::GetContactPoint( Vector &out )
{
	out = m_Contacts[ m_nCurrent ].vecPoint;
}

//-------------------------------------------------------------------------------------------------

void JoltPhysicsFrictionSnapshot::GetSurfaceNormal( Vector &out )
{
	out = m_Contacts[ m_nCurrent ].vecNormal;
}

float JoltPhysicsFrictionSnapshot::GetNormalForce()
{
	return m_Contacts[ m_nCurrent ].flForce;
}

float JoltPhysicsFrictionSnapshot::GetEnergyAbsorbed()
{
	return 0.0f;
}

//-------------------------------------------------------------------------------------------------

void JoltPhysicsFrictionSnapshot::RecomputeFriction()
{
	
}

void JoltPhysicsFrictionSnapshot::ClearFrictionForce()
{

}

//-------------------------------------------------------------------------------------------------

void JoltPhysicsFrictionSnapshot::MarkContactForDelete()
{

}

void JoltPhysicsFrictionSnapshot::DeleteAllMarkedContacts( bool wakeObjects )
{

}

//-------------------------------------------------------------------------------------------------

void JoltPhysicsFrictionSnapshot::NextFrictionData()
{
	m_nCurrent++;
}

float JoltPhysicsFrictionSnapshot::GetFrictionCoefficient()
{
	return 0.0f;
}
