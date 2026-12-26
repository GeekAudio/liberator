#!/usr/bin/perl
use strict;
use warnings;
use Digest::SHA qw(sha256_hex);
sub readb { my($p)=@_; open my $f,'<:raw',$p or die "$p: $!"; local $/; <$f> }
sub writeb { my($p,$b)=@_; open my $f,'>:raw',$p or die "$p: $!"; print {$f} $b or die "$p: $!"; close $f or die "$p: $!"; }
sub u32 { unpack('V',substr($_[0],$_[1],4)) }
sub u64 { unpack('Q<',substr($_[0],$_[1],8)) }
sub info_section {
    my ($b)=@_; die 'not x86_64 Mach-O' unless substr($b,0,12) eq pack('V3',0xfeedfacf,0x01000007,3);
    my($n,$sz)=(u32($b,16),u32($b,20)); die 'invalid load commands' if $n>1024 || $sz>length($b)-32;
    my(@found,$p); $p=32;
    for(1..$n){ die 'truncated command' if $p+8>32+$sz; my($c,$z)=(u32($b,$p),u32($b,$p+4)); die 'invalid command' if $z<8||$p+$z>32+$sz;
      if($c==0x19){die 'bad segment' if $z<72;my $ns=u32($b,$p+64);die 'bad sections' if $ns>($z-72)/80;
        for(my $j=0;$j<$ns;$j++){my $s=$p+72+80*$j;next unless unpack('Z16',substr($b,$s,16)) eq '__info_plist' && unpack('Z16',substr($b,$s+16,16)) eq '__TEXT';my($size,$off)=(u64($b,$s+40),u32($b,$s+48));die 'invalid info' if !$size || $size>65536 || $off<32+$sz || $off+$size>length($b);push @found,[$off,$size,$s+40];}}
      $p+=$z;
    }
    die 'info plist missing or duplicate' unless @found==1; return @{$found[0]};
}
sub slices {
    my($b)=@_;die 'not expected 3-slice fat' unless substr($b,0,8) eq pack('N2',0xcafebabe,3);
    my @want=([0x01000007,3],[0x0100000c,0x80000002],[0x0100000c,0x8000000c]);my @out;my $prev=68;
    for my $i(0..2){my($c,$s,$o,$z,$a)=unpack('N5',substr($b,8+20*$i,20));die 'slice mismatch' if $c!=$want[$i][0]||$s!=$want[$i][1]||$a>20||$o%(1<<$a)||$o<$prev||!$z||$o+$z>length($b);my $v=substr($b,$o,$z);die 'slice header mismatch' unless substr($v,0,12) eq pack('V3',0xfeedfacf,$c,$s);push @out,[$c,$s,$a,$v];$prev=$o+$z;}
    return @out;
}
sub info_bytes { my($b)=@_; my($o,$z)=info_section($b); return substr($b,$o,$z); }
if(@ARGV==4 && $ARGV[0] eq 'prepare'){
    my @s=slices(readb($ARGV[1]));my $info=info_bytes($s[0][3]);my $new=readb($ARGV[2]);my($o,$z,$sf)=info_section($new);die 'info too large' if length($info)>$z;
    substr($new,$o,$z)=$info.("\0" x ($z-length($info)));substr($new,$sf,8)=pack('Q<',length($info));die 'info mismatch' unless info_bytes($new) eq $info;writeb($ARGV[3],$new);
} elsif(@ARGV==4 && $ARGV[0] eq 'assemble'){
    my @s=slices(readb($ARGV[1]));my $new=readb($ARGV[2]);die 'info changed' unless info_bytes($new) eq info_bytes($s[0][3]);$s[0][3]=$new;my $b=pack('N2',0xcafebabe,3).("\0" x 60);
    for my $i(0..2){my($c,$s,$a,$v)=@{$s[$i]};my $o=(length($b)+(1<<$a)-1)&~((1<<$a)-1);$b.="\0" x ($o-length($b));substr($b,8+20*$i,20)=pack('N5',$c,$s,$o,length($v),$a);$b.=$v;}
    my @test=slices($b);for my $i(0..2){die 'repack mismatch' unless $s[$i][3] eq $test[$i][3];}writeb($ARGV[3],$b);
} elsif(@ARGV==3 && $ARGV[0] eq 'verify'){
    my @a=slices(readb($ARGV[1]));my @b=slices(readb($ARGV[2]));die 'info changed' unless info_bytes($a[0][3]) eq info_bytes($b[0][3]);for my $i(1,2){die 'ARM slice changed' unless $a[$i][3] eq $b[$i][3];} print 'Info plist and both ARM slices unchanged',"\n";
} else {die 'usage: prepare original template x86 | assemble original signed-x86 output | verify original output';}
