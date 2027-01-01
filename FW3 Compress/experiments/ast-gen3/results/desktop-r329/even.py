from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'waves.py').read_text())
patch('stream.hpp','x.size()+unit>=lanes*standard','x.size()>(lanes-1)*standard')
patch('stream.hpp','''    // Preserve two full waves when the final job is within one
    // quantum of its peers. Coarsen only an already uneven queue.''','''    // Never remove jobs if all workers have a second job.
    // Coarsen only queues that already have an incomplete wave.''')
(dst/'even.cpp').write_text((dst/'waves.cpp').read_text())
