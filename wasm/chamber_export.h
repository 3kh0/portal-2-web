#ifndef CHAMBER_EXPORT_H
#define CHAMBER_EXPORT_H

#include <vector>

class KeyValues;
class CUtlBuffer;

enum ChamberMark_t
{
	MARK_LINE,
	MARK_CORNER,
	MARK_SIGN,
	MARK_PANEL,
	MARK_TIMER,
	MARK_EXIT,
	MARK_ARROW
};

struct ChamberMark
{
	int nKind;
	int nLink;			// -1 or a place in the Connections block
	int nSign;
	float from[3], to[3];
	float normal[3], up[3];
};

// returns false when an item is not usable as it stands
bool ExportChamber( KeyValues *pChamber, KeyValues *pItemData, CUtlBuffer &vmf );
const char *ChamberExportError();

const int MAX_CHAMBER_SIZE = 40;

void ChamberMarks( KeyValues *pChamber, KeyValues *pItemData, std::vector< ChamberMark > &marks );

enum { BUDGET_EDICTS, BUDGET_BRUSHES, BUDGET_SIDES, BUDGET_OVERLAYS, BUDGET_COUNT };
void ChamberBudget( KeyValues *pChamber, KeyValues *pItemData, int nCounts[BUDGET_COUNT] );

const char *ChamberPropertyKey( const char *pName );

#endif
