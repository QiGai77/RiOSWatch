#include "preview_view_state.h"
#include <cassert>
#include <iostream>
int main(){
 RioDocumentView view;RioDocumentRequest first,next;
 assert(view.open(42,7,9,3));assert(view.request(0,1,0,0,160,first));assert(view.request(1,2,0,1,320,next));
 assert(!view.accept({first,160,160,51200,true}));assert(!view.accept({next,320,320,204800,false}));assert(!view.accept({next,320,320,204799,true}));
 assert(view.accept({next,320,320,204800,true}));assert(!view.accept({next,320,320,204800,true}));
 assert(!view.request(3,1,0,0,160,next));assert(!view.request(0,2,2,0,160,next));
 assert(view.request(2,1,0,0,160,next));view.disconnect();assert(!view.accept({next,160,160,51200,true}));
 assert(view.open(43,7,9,3));RioDocumentRequest fresh;assert(view.request(0,1,0,0,160,fresh));assert(fresh.nonce!=first.nonce);
 assert(view.request(0,1,0,0,466,fresh));assert(!view.accept({fresh,466,466,434311,true}));assert(view.accept({fresh,466,466,434312,true}));assert(!view.request(0,1,0,0,467,fresh));
 std::cout<<"document viewport scope/state checks PASS\n";
}
