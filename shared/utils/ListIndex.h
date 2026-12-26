// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LISTINDEX_H
#define LISTINDEX_H

#include <algorithm>
#include <vector>

/** An index after the entry at `erased` left its list; -1 when it was that one. */
inline int IndexAfterErase(int index, int erased)
{
    return index == erased ? -1 : index > erased ? index - 1 : index;
}

/** The same for a list of indexes: the one that left goes. */
inline void EraseListIndex(std::vector<int>& indices, int erased)
{
    indices.erase(std::remove(indices.begin(), indices.end(), erased), indices.end());
    for(int& index : indices)
    {
        index = IndexAfterErase(index, erased);
    }
}

#endif
