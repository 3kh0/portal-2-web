#ifndef WASM_NO_GC_RTIME_H
#define WASM_NO_GC_RTIME_H

#include <time.h>

class CRTime
{
public:
	CRTime() : m_nTime( RTime32TimeCur() ) {}
	void SetFromCurrentTime( int nOffset ) { m_nTime = RTime32TimeCur() + nOffset; }
	RTime32 GetRTime32() const { return m_nTime; }
	int GetYear() const { return Local().tm_year + 1900; }
	int GetMonth() const { return Local().tm_mon; }
	int GetDayOfMonth() const { return Local().tm_mday; }
	int GetHour() const { return Local().tm_hour; }
	int GetMinute() const { return Local().tm_min; }
	int GetSecond() const { return Local().tm_sec; }
	static void UpdateRealTime() {}
	static RTime32 RTime32TimeCur() { return (RTime32)time( NULL ); }
private:
	tm Local() const
	{
		const time_t nTime = m_nTime;
		tm local;
		localtime_r( &nTime, &local );
		return local;
	}
	RTime32 m_nTime;
};

#endif
