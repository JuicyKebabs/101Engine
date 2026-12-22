#pragma once

//--------------------------------------------------------------------
// Property Layout
// Utility functions for creating property tables and rows in the UI.
//--------------------------------------------------------------------

namespace editor::ui
{

bool BeginPropertyTable(const char* id);
void BeginPropertyRow(const char* label);
void EndPropertyTable();

}