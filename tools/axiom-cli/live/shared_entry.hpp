#pragma once
namespace axiom::cli::live {
// Returns true when an explicit shared role was selected, writing its status.
bool shared_entry(int argc,char** argv,int& status);
}
